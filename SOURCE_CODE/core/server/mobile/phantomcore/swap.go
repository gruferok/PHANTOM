package phantomcore

// Hot swap: the running config routes through {"type":"phantom-slot","tag":"proxy",
// "target":"server@<n>"}. A swap creates server@<n+1> (with its own Xray when the
// server needs one), moves the slot onto it and retires generation n — at once
// when interrupting, otherwise after a drain. The tun, DNS and everything that
// holds "proxy" stay as they are. Desktop counterpart: core/server/server_swap.go.

import (
	"encoding/json"
	"strconv"
	"strings"
	"time"

	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/slot"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	E "github.com/sagernet/sing/common/exceptions"
	F "github.com/sagernet/sing/common/format"
	"github.com/sagernet/sing/service"
	"github.com/xtls/xray-core/core"
)

const (
	proxySlotTag     = "proxy"
	generationPrefix = "server@"
	// How long a generation replaced without interrupting keeps serving the
	// connections it already carries.
	retireDrain = 30 * time.Second
)

// SwapOutbound moves the proxy slot onto the outbound of probeJson ({"outbound",
// "xray"}, the probe format). interrupt closes the replaced server's connections
// now; otherwise they get 30 s before it is removed.
func SwapOutbound(probeJson string, interrupt bool) (err error) {
	defer recoverError(&err)
	stateMu.Lock()
	defer stateMu.Unlock()
	current := running
	if current == nil {
		return E.New("swap: core is not running")
	}
	proxySlot, err := findProxySlot(current.box)
	if err != nil {
		return err
	}
	oldTag := proxySlot.Now()
	generation, ok := generationOf(oldTag)
	if !ok {
		return E.New("swap: slot target ", oldTag, " is not ", generationPrefix, "<n>")
	}
	newTag := generationPrefix + strconv.Itoa(generation+1)

	var spec probeSpec
	if err = json.Unmarshal([]byte(probeJson), &spec); err != nil {
		return E.Cause(err, "swap: decode")
	}
	if hasXray(spec.Detour) {
		// A swap replaces the live proxy slot with one outbound; a chained probe
		// would need a second outbound in the running box too, which the slot does
		// not own. Saying so beats starting an outbound whose detour is missing.
		return E.New("swap: a chained probe cannot be swapped in")
	}
	var outboundJson map[string]any
	if err = json.Unmarshal(spec.Outbound, &outboundJson); err != nil || outboundJson == nil {
		return E.New("swap: no outbound")
	}
	outboundJson["tag"] = newTag

	var xrayInstance *core.Instance
	if hasXray(spec.Xray) {
		// A fresh port: the old generation's Xray keeps its own until it retires.
		xrayConfig, err := isolateXrayPorts(spec.Xray, outboundJson)
		if err != nil {
			return E.Cause(err, "swap")
		}
		xrayInstance, err = startXray(string(xrayConfig), current.platform)
		if err != nil {
			return E.Cause(err, "swap")
		}
		if err = waitXrayInbounds(xrayConfig, xrayReadyTimeout); err != nil {
			_ = xrayInstance.Close()
			return E.Cause(err, "swap")
		}
	}
	closeNewXray := func() {
		if xrayInstance != nil {
			_ = xrayInstance.Close()
		}
	}

	if err = createOutbound(current.box, outboundJson); err != nil {
		closeNewXray()
		return err
	}
	if err = proxySlot.Retarget(newTag, interrupt || proxySlot.InterruptExistConnections()); err != nil {
		_ = current.box.Outbound().Remove(newTag)
		closeNewXray()
		return E.Cause(err, "swap")
	}
	if xrayInstance != nil {
		current.xrays[newTag] = xrayInstance
	}

	if interrupt {
		retireGeneration(current, oldTag)
	} else {
		current.retires = append(current.retires, time.AfterFunc(retireDrain, func() {
			stateMu.Lock()
			defer stateMu.Unlock()
			// A Stop or a new Start since then has closed everything already.
			if running == current {
				retireGeneration(current, oldTag)
			}
		}))
	}
	return nil
}

// createOutbound creates one outbound in the running box, the way box.New does
// (and createGeneration on the desktop): options decoded in the box's registry
// context, the tag in the inbound context.
func createOutbound(box *boxbox.Box, outboundJson map[string]any) error {
	config, err := json.Marshal(map[string]any{"outbounds": []any{outboundJson}})
	if err != nil {
		return err
	}
	options, err := parseOptions(box.Context(), string(config))
	if err != nil {
		return E.Cause(err, "swap")
	}
	outbound := options.Outbounds[0]
	outboundCtx := adapter.WithContext(box.Context(), &adapter.InboundContext{Outbound: outbound.Tag})
	err = box.Outbound().Create(outboundCtx, box.Router(),
		box.LogFactory().NewLogger(F.ToString("outbound/", outbound.Type, "[", outbound.Tag, "]")),
		outbound.Tag, outbound.Type, outbound.Options)
	if err != nil {
		return E.Cause(err, "swap: create outbound ", outbound.Tag)
	}
	return nil
}

// retireGeneration closes what still runs through tag, removes the outbound and
// closes its Xray. Called under stateMu.
func retireGeneration(current *session, tag string) {
	closeConnectionsThrough(current.box, tag)
	if err := current.box.Outbound().Remove(tag); err != nil && current.logs != nil {
		current.logs.Log(LogLevelWarn, "swap: remove "+tag+": "+err.Error())
	}
	if instance, found := current.xrays[tag]; found {
		_ = instance.Close()
		delete(current.xrays, tag)
	}
}

// closeConnectionsThrough closes the connections whose outbound or chain is tag.
// A connection from an inbound is dialed through the slot's target, never
// wrapped by the slot, so Retarget alone does not cut it (see slot.go).
func closeConnectionsThrough(box *boxbox.Box, tag string) {
	manager := service.PtrFromContext[trafficcontrol.Manager](box.Context())
	if manager == nil {
		return
	}
	for _, connection := range manager.Connections() {
		if connection.Outbound != tag && !containsTag(connection.Chain, tag) {
			continue
		}
		if tracker := manager.Connection(connection.ID); tracker != nil {
			_ = tracker.Close()
		}
	}
}

func containsTag(chain []string, tag string) bool {
	for _, member := range chain {
		if member == tag {
			return true
		}
	}
	return false
}

func findProxySlot(box *boxbox.Box) (*slot.Slot, error) {
	outbound, found := box.Outbound().Outbound(proxySlotTag)
	if !found {
		return nil, E.New("no phantom-slot outbound, restart instead")
	}
	proxySlot, isSlot := outbound.(*slot.Slot)
	if !isSlot {
		return nil, E.New("no phantom-slot outbound, restart instead")
	}
	return proxySlot, nil
}

func generationOf(tag string) (int, bool) {
	if !strings.HasPrefix(tag, generationPrefix) {
		return 0, false
	}
	generation, err := strconv.Atoi(strings.TrimPrefix(tag, generationPrefix))
	if err != nil || generation <= 0 {
		return 0, false
	}
	return generation, true
}

// currentSlotTarget is the tag the proxy slot points at, "" when there is none.
// For tests.
func currentSlotTarget() string {
	stateMu.Lock()
	defer stateMu.Unlock()
	if running == nil {
		return ""
	}
	proxySlot, err := findProxySlot(running.box)
	if err != nil {
		return ""
	}
	return proxySlot.Now()
}
