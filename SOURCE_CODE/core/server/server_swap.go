// v2: hot swap — SwapOutbounds and ReplaceRules.
//
// A swap replaces the outbounds of a running instance instead of restarting it.
// The generated config gives every outbound of a build a tag ending in "@<g>" and
// points a handful of stable slots (proxy, warp-bypass, rslot-<k>, *-tail) at them;
// a swap creates the next generation beside the live one, moves the slots, and
// retires the old generation. Nothing that holds an outbound object through
// `detour` — dns-remote, NTP, the links of a chain — notices, because the objects
// under the slot tags never change.
//
// The order matters and is not negotiable:
//  1. parse everything, so a malformed request changes nothing;
//  2. bring the new generation's Xray sidecar up;
//  3. create endpoints, then outbounds, in the order the request lists them
//     (nearest to the PC first) — any failure rolls the whole call back and leaves
//     the live generation running;
//  4. retarget the slots, tails first;
//  5. retire the old generation, at once or after a drain — in a goroutine that
//     holds retireMu and never lifecycleMu, so a slow Close blocks neither Stop
//     nor the next swap;
//  6. a sweeper picks up whatever a failed retire left behind.
package main

import (
	"ThroneCore/gen"
	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/slot"
	"ThroneCore/internal/xray"
	"context"
	"log"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	F "github.com/sagernet/sing/common/format"
	"github.com/sagernet/sing/common/json"
	"github.com/sagernet/sing/service"
	"github.com/xtls/xray-core/core"
	xthrone "github.com/xtls/xray-core/throne"
	xinternet "github.com/xtls/xray-core/transport/internet"
)

// The generation a profile starts at. The GUI resets its counter on Start, and
// adoptStartGeneration corrects this from the config actually loaded if it ever
// does not.
const startGeneration = 1

// How long a retire keeps starting removes before it leaves the rest to the
// sweeper. It bounds how long retireMu is held — and with it how long a Stop or
// the next retire waits — to this plus one close. Only tailscale/wireguard
// endpoints are slow to close. A variable so a test can shrink it.
var retireBudget = 15 * time.Second

const (
	// A close longer than this is worth a line of its own: it is what a Stop that
	// took long was waiting for.
	slowCloseNotice = 2 * time.Second
	// How often the drain wait looks at the connection table.
	drainPollInterval = time.Second
	// How often orphan generations are looked for.
	sweepInterval = time.Minute
)

// Guards the generation bookkeeping below. Never held across a Create, a Remove or
// a Close, so a slow outbound cannot block a status poll.
var swapMu sync.Mutex

// Serialises everything that removes outbounds off the RPC thread — the retire
// goroutines and the sweeper — against each other and against Stop. A retire
// holds it for its whole remove loop and holds nothing else meanwhile, so
// lifecycleMu stays free for Stop and the next swap however long a Close takes.
// Stop takes it after cancelling the drain waits, which makes it wait for an
// in-flight remove loop instead of racing it: a Remove that reached the manager
// after Manager.Close would panic (the closed manager keeps its tag map but drops
// its slice). Lock order: lifecycleMu → retireMu → swapMu, each optional.
var retireMu sync.Mutex

// The generation the live instance is running. 0 while nothing runs.
var currentGeneration int

// Retires in flight, by the generation they will retire. The handle is a value the
// retire can compare itself against, so a goroutine that has been superseded does
// not delete its replacement's entry.
type retireHandle struct {
	cancel context.CancelFunc
}

var pendingRetire = map[int]*retireHandle{}

func setCurrentGeneration(generation int) {
	swapMu.Lock()
	defer swapMu.Unlock()
	currentGeneration = generation
}

func liveGeneration() int {
	swapMu.Lock()
	defer swapMu.Unlock()
	return currentGeneration
}

// adoptStartGeneration records the generation the config that just started belongs
// to: normally 1, but taken from the tags themselves so the sweeper can never
// mistake a live generation for an orphan if the GUI ever starts at another number.
//
// A config without a phantom-slot has no generations at all — a custom full
// config, or a build from before the slots — and any "@<digits>" its tags carry is
// the user's, not ours. Such an instance stays at generation 0, which both the
// sweeper and SwapOutbounds read as "not swappable", so nothing of it is ever
// retired.
func adoptStartGeneration(box *boxbox.Box) {
	if !hasSlot(box) {
		setCurrentGeneration(0)
		return
	}
	highest := startGeneration
	for _, member := range allMembers(box) {
		if generation, ok := generationOfTag(member.tag); ok && generation > highest {
			highest = generation
		}
	}
	setCurrentGeneration(highest)
}

func hasSlot(box *boxbox.Box) bool {
	for _, outbound := range box.Outbound().Outbounds() {
		if _, isSlot := outbound.(*slot.Slot); isSlot {
			return true
		}
	}
	return false
}

// cancelPendingRetires stops every drain wait without waiting for it. A retire
// that is already past its wait is holding retireMu; Stop takes that next, which
// is how it waits for the remove loop to finish.
func cancelPendingRetires() {
	swapMu.Lock()
	handles := make([]*retireHandle, 0, len(pendingRetire))
	for _, handle := range pendingRetire {
		handles = append(handles, handle)
	}
	swapMu.Unlock()
	for _, handle := range handles {
		handle.cancel()
	}
}

func resetSwapState() {
	swapMu.Lock()
	defer swapMu.Unlock()
	currentGeneration = 0
	pendingRetire = map[int]*retireHandle{}
}

// logSwap puts a line where a post-mortem will find it: the core's stderr, which
// the GUI copies into throne.log and filters into throne-events.log on the
// "[swap]" needle. Deliberately not the box logger: that one honours the config's
// log_level, and a level above info would silently drop the very lines the
// design promises for throne-events.log.
func logSwap(args ...any) {
	log.Println(F.ToString(args...))
}

// ---- generation tags ----

// generationOfTag reads the "@<g>" suffix the generator appends to every outbound
// of a build. Stable slot tags (proxy, warp-bypass, rslot-0) carry no suffix and
// belong to no generation, which is the whole point of them.
func generationOfTag(tag string) (int, bool) {
	at := strings.LastIndexByte(tag, '@')
	if at < 0 || at == len(tag)-1 {
		return 0, false
	}
	generation, err := strconv.Atoi(tag[at+1:])
	if err != nil || generation <= 0 {
		return 0, false
	}
	return generation, true
}

// A member of a generation: an outbound or an endpoint, which are removed through
// different managers but must be ordered against each other.
type generationMember struct {
	tag        string
	isEndpoint bool
	// Dependencies within the same generation, i.e. what this member detours to.
	dependencies []string
}

// allMembers lists every outbound and endpoint the instance has, in the order the
// managers hold them (creation order).
func allMembers(box *boxbox.Box) []generationMember {
	var members []generationMember
	for _, endpoint := range box.Endpoint().Endpoints() {
		members = append(members, generationMember{
			tag:          endpoint.Tag(),
			isEndpoint:   true,
			dependencies: endpoint.Dependencies(),
		})
	}
	for _, outbound := range box.Outbound().Outbounds() {
		members = append(members, generationMember{
			tag:          outbound.Tag(),
			dependencies: outbound.Dependencies(),
		})
	}
	return members
}

// liveGenerations reports every generation number the instance currently carries.
func liveGenerations(box *boxbox.Box) map[int]bool {
	found := make(map[int]bool)
	for _, member := range allMembers(box) {
		if generation, ok := generationOfTag(member.tag); ok {
			found[generation] = true
		}
	}
	return found
}

// retireOrder returns the members of one generation in the order they must be
// removed: a member always comes before whatever it depends on.
//
// This is not cosmetic. Manager.Remove refuses a tag something still depends on.
// A refusal now leaves the tag registered for a later sweep, but removing members
// in dependency order avoids deferring part of every chain and, more importantly,
// never closes a dialer that another live member still uses.
//
// For a chain that means exit first (main@g, which detours to main-1@g), then
// inwards to the link nearest the PC. Members left over after the sort — only
// possible with a dependency cycle, which the fork rejects at start — go last.
func retireOrder(box *boxbox.Box, generation int) []generationMember {
	var members []generationMember
	inGeneration := make(map[string]bool)
	for _, member := range allMembers(box) {
		if found, ok := generationOfTag(member.tag); ok && found == generation {
			members = append(members, member)
			inGeneration[member.tag] = true
		}
	}
	// Reverse creation order breaks ties the way the request built them: the exit
	// is created last, so it is retired first.
	for i, j := 0, len(members)-1; i < j; i, j = i+1, j-1 {
		members[i], members[j] = members[j], members[i]
	}

	dependents := make(map[string]int, len(members))
	deps := make(map[string][]string, len(members))
	for _, member := range members {
		for _, dependency := range member.dependencies {
			if dependency == member.tag || !inGeneration[dependency] {
				continue
			}
			deps[member.tag] = append(deps[member.tag], dependency)
			dependents[dependency]++
		}
	}

	order := make([]generationMember, 0, len(members))
	taken := make(map[string]bool, len(members))
	for len(order) < len(members) {
		progressed := false
		for _, member := range members {
			if taken[member.tag] || dependents[member.tag] > 0 {
				continue
			}
			taken[member.tag] = true
			order = append(order, member)
			for _, dependency := range deps[member.tag] {
				dependents[dependency]--
			}
			progressed = true
		}
		if progressed {
			continue
		}
		for _, member := range members {
			if !taken[member.tag] {
				order = append(order, member)
			}
		}
		break
	}
	return order
}

// generationConnections counts the live connections routed through a generation.
// known is false when there is no traffic manager to ask (enable_stats off): the
// count is then unknown, not zero, and a drain must run its full window.
func generationConnections(box *boxbox.Box, generation int) (count int, known bool) {
	manager := service.PtrFromContext[trafficcontrol.Manager](box.Context())
	if manager == nil {
		return 0, false
	}
	for _, connection := range manager.Connections() {
		if connectionInGeneration(connection, generation) {
			count++
		}
	}
	return count, true
}

// closeGenerationConnections closes every live connection routed through a
// generation and reports how many, which is the "C connections closed" of the retire
// line. This, rather than the slots' interrupt groups, is what actually cuts the
// traffic of a replaced server: the router hands an inbound's connection to the
// target outbound's own dialer, so the slot never sees the socket (Selector behaves
// the same way, and the slot is deliberately a one-member Selector). Matching on the
// connection's chain instead catches every case — a chain link, a group member, a
// bridge to Xray.
//
// It needs the traffic manager, which exists when the config enables the Clash API —
// PHANTOM's `enable_stats`, on by default. With it off there is nothing to enumerate
// connections with, and the sockets of a retired generation live until their peers
// close them; the tunnel itself is unaffected either way.
func closeGenerationConnections(box *boxbox.Box, generation int) int {
	manager := service.PtrFromContext[trafficcontrol.Manager](box.Context())
	if manager == nil {
		return 0
	}
	closed := 0
	for _, connection := range manager.Connections() {
		if !connectionInGeneration(connection, generation) {
			continue
		}
		tracker := manager.Connection(connection.ID)
		if tracker == nil {
			continue
		}
		_ = tracker.Close()
		closed++
	}
	return closed
}

func connectionInGeneration(connection *trafficcontrol.TrackerMetadata, generation int) bool {
	for _, tag := range connection.Chain {
		if found, ok := generationOfTag(tag); ok && found == generation {
			return true
		}
	}
	if found, ok := generationOfTag(connection.Outbound); ok && found == generation {
		return true
	}
	return false
}

// ---- the Xray sidecar of a generation ----

// xrayRequest is the sidecar half of a LoadConfigReq or a SwapOutboundsReq; the
// two carry the same fields with the same meaning.
type xrayRequest struct {
	needXray        bool
	config          string
	lazyStart       bool
	idleSeconds     int32
	fullConfigs     []string
	fullIdleSeconds int32
	dnsAddress      string
	dnsStrategy     string
}

func xrayRequestFromSwap(in *gen.SwapOutboundsReq) xrayRequest {
	return xrayRequest{
		needXray:        in.GetNeedXray(),
		config:          in.GetXrayConfig(),
		lazyStart:       in.GetXrayLazyStart(),
		idleSeconds:     in.GetXrayIdleSeconds(),
		fullConfigs:     in.GetXrayFullConfigs(),
		fullIdleSeconds: in.GetXrayFullIdleSeconds(),
		dnsAddress:      in.GetXrayOutboundDnsAddress(),
		dnsStrategy:     in.GetXrayOutboundDnsStrategy(),
	}
}

// prepareFunc returns what every instance of this generation needs applied before
// it starts: the current egress interface, and the outbound resolver if the
// profile asked for one.
func (r xrayRequest) prepareFunc() func(*core.Instance) error {
	return func(instance *core.Instance) error {
		instance.SetEgress(currentEgress())
		if r.dnsAddress == "" {
			return nil
		}
		resolver, err := xthrone.NewResolver(r.dnsAddress)
		if err != nil {
			return E.Cause(err, "failed to create Xray outbound DNS resolver")
		}
		instance.SetOutboundDNS(resolver, xinternet.ParseDomainStrategy(r.dnsStrategy))
		return nil
	}
}

// startXrayGeneration brings one generation's sidecars up and publishes them.
// Published only once fully up; on any failure the generation is closed and
// forgotten, so the caller has nothing to unwind.
func startXrayGeneration(generation int, request xrayRequest) error {
	prepare := request.prepareFunc()

	if request.needXray {
		if request.lazyStart {
			gate, err := xray.StartGate(request.config,
				time.Duration(request.idleSeconds)*time.Second, prepare)
			if err != nil {
				return err
			}
			setXray(generation, nil, gate)
		} else {
			instance, err := xray.CreateXrayInstance(request.config)
			if err != nil {
				return err
			}
			if err = prepare(instance); err != nil {
				instance.Close()
				return err
			}
			if err = instance.Start(); err != nil {
				instance.Close()
				return err
			}
			setXray(generation, instance, nil)
		}
	}

	if len(request.fullConfigs) > 0 {
		gates, err := startXrayFullGates(request.fullConfigs,
			time.Duration(request.fullIdleSeconds)*time.Second, prepare)
		if err != nil {
			closeXrayGeneration(generation)
			return err
		}
		setXrayFullGates(generation, gates)
	}
	return nil
}

// ---- SwapOutbounds ----

// what one request asks to create, already parsed and validated.
type swapPlan struct {
	generation int
	endpoints  []option.Endpoint
	outbounds  []option.Outbound
	// The slots to move, already resolved to objects and ordered: tails first
	// (they feed the Xray bridges), then warp-bypass, then proxy and rslot-<k>.
	retargets []swapRetarget
}

type swapRetarget struct {
	slot   *slot.Slot
	target string
}

func (s *server) SwapOutbounds(ctx context.Context, in *gen.SwapOutboundsReq) (out *gen.SwapOutboundsResp, _ error) {
	lifecycleMu.Lock()
	defer lifecycleMu.Unlock()

	startedAt := time.Now()
	out = &gen.SwapOutboundsResp{Error: To(""), AppliedMs: To(int32(0))}
	kept := liveGeneration()
	fail := func(err error) (*gen.SwapOutboundsResp, error) {
		if kept > 0 {
			logSwap("[swap] failed: ", err.Error(), ", generation ", kept, " kept")
		} else {
			// Nothing runs, or the instance has no generations to keep.
			logSwap("[swap] failed: ", err.Error(), ", nothing changed")
		}
		out.Error = To(err.Error())
		return out, nil
	}

	box := currentBox()
	if box == nil {
		return fail(errInstanceNotRunning)
	}

	// 1. Parse and validate everything before a single thing changes.
	plan, err := planSwap(box, in)
	if err != nil {
		return fail(err)
	}

	// 2. The new generation's sidecar, beside the live one.
	if err = startXrayGeneration(plan.generation, xrayRequestFromSwap(in)); err != nil {
		return fail(E.Cause(err, "start Xray of generation ", plan.generation))
	}

	// 3. Endpoints, then outbounds, in the order the request lists them. Anything
	// that fails takes the whole generation back out; the live one is untouched.
	created, err := createGeneration(box, plan)
	if err != nil {
		unwindGeneration(box, created)
		closeXrayGeneration(plan.generation)
		return fail(err)
	}

	// 4. Move the slots. A retarget can only fail on a target that does not
	// exist, which step 3 has just created, but roll back anyway rather than
	// leave the slots half moved.
	interrupt := in.GetInterruptExisting()
	previous := make([]string, len(plan.retargets))
	for i, retarget := range plan.retargets {
		previous[i] = retarget.slot.Now()
		if err = retarget.slot.Retarget(retarget.target, interrupt || retarget.slot.InterruptExistConnections()); err != nil {
			// Put the slots that did move back where they were. Their old
			// targets belong to the generation being kept, so they are still
			// there and this cannot fail for want of one.
			for j := i - 1; j >= 0; j-- {
				if restoreErr := plan.retargets[j].slot.Retarget(previous[j], false); restoreErr != nil {
					logSwap("[swap] could not restore slot ", plan.retargets[j].slot.Tag(),
						" to ", previous[j], ": ", restoreErr.Error())
				}
			}
			unwindGeneration(box, created)
			closeXrayGeneration(plan.generation)
			return fail(err)
		}
	}

	setCurrentGeneration(plan.generation)
	applied := time.Since(startedAt)
	out.AppliedMs = To(int32(applied.Milliseconds()))
	logSwap("[swap] generation ", plan.generation, " applied in ", applied.Milliseconds(), " ms")

	// 5. Retire the generation the slots just left.
	if retire := int(in.GetRetireGeneration()); retire > 0 && retire != plan.generation {
		// Interrupting the old connections is what makes a drain pointless: there
		// is nothing left to wait for. Either way this runs off the RPC's thread,
		// because closing a tailscale or wireguard endpoint takes seconds and the
		// GUI is waiting on this reply.
		drain := time.Duration(in.GetDrainSeconds()) * time.Second
		if interrupt {
			drain = 0
		}
		scheduleRetire(box, retire, drain)
	}
	return out, nil
}

// planSwap turns a request into something that can be applied without any chance
// of a parse error halfway through. Every JSON blob is decoded in the box's own
// context, so the registries (including phantom-slot) are the running ones.
func planSwap(box *boxbox.Box, in *gen.SwapOutboundsReq) (*swapPlan, error) {
	generation := int(in.GetGeneration())
	if generation <= 0 {
		return nil, E.New("swap: generation must be positive, got ", generation)
	}
	// Generations only ever go up. Accepting one that does not would make the
	// sweeper treat the new generation as an orphan a minute later, and a repeat
	// of the live number would have Create close the outbounds still in use.
	live := liveGeneration()
	if live <= 0 {
		return nil, E.New("swap: the running instance has no phantom-slot outbound, restart the profile instead")
	}
	if generation <= live {
		return nil, E.New("swap: generation ", generation, " is not newer than the running generation ", live)
	}

	boxCtx := box.Context()
	plan := &swapPlan{generation: generation}
	seen := make(map[string]bool)

	for i, raw := range in.GetEndpoints() {
		endpoint, err := json.UnmarshalExtendedContext[option.Endpoint](boxCtx, []byte(raw))
		if err != nil {
			return nil, E.Cause(err, "swap: parse endpoint[", i, "]")
		}
		if err = checkGenerationTag(box, endpoint.Tag, generation, "endpoint", seen); err != nil {
			return nil, err
		}
		plan.endpoints = append(plan.endpoints, endpoint)
	}
	for i, raw := range in.GetOutbounds() {
		outbound, err := json.UnmarshalExtendedContext[option.Outbound](boxCtx, []byte(raw))
		if err != nil {
			return nil, E.Cause(err, "swap: parse outbound[", i, "]")
		}
		if err = checkGenerationTag(box, outbound.Tag, generation, "outbound", seen); err != nil {
			return nil, err
		}
		plan.outbounds = append(plan.outbounds, outbound)
	}

	// The slots, resolved now so a wrong tag costs nothing.
	var tails, bypass, rest []swapRetarget
	retargetedSlots := make(map[string]bool)
	for i, target := range in.GetSlotTargets() {
		tag, to := target.GetSlot(), target.GetTarget()
		if tag == "" || to == "" {
			return nil, E.New("swap: slot_targets[", i, "] is incomplete")
		}
		if retargetedSlots[tag] {
			return nil, E.New("swap: slot ", tag, " is retargeted more than once")
		}
		retargetedSlots[tag] = true
		found, loaded := box.Outbound().Outbound(tag)
		if !loaded {
			return nil, E.New("swap: no outbound with tag ", tag, " to retarget")
		}
		asSlot, isSlot := found.(*slot.Slot)
		if !isSlot {
			return nil, E.New("swap: outbound ", tag, " is a ", found.Type(), ", not a ", slot.Type)
		}
		// The target is either something this request creates or a stable tag
		// with no generation. A tag of any other generation is refused: that
		// generation is retired — by this request or by the sweeper — while the
		// slot still points into it, and the router would then find nothing
		// behind the slot.
		if !seen[to] {
			if found, ok := generationOfTag(to); ok {
				return nil, E.New("swap: slot ", tag, " target ", to, " belongs to generation ", found,
					", which this request does not create")
			}
			if _, exists := box.Outbound().Outbound(to); !exists {
				return nil, E.New("swap: slot ", tag, " target ", to, " does not exist")
			}
		}
		entry := swapRetarget{slot: asSlot, target: to}
		switch {
		// The tails feed the Xray -> sing-box bridges. They move first so the
		// new sidecar's first connection already lands on the new chain.
		case strings.HasSuffix(tag, "-tail"):
			tails = append(tails, entry)
		// warp-bypass carries the real proxy underneath warp, so it has to be
		// in place before proxy starts pointing at the new warp outbound.
		case tag == "warp-bypass":
			bypass = append(bypass, entry)
		default:
			rest = append(rest, entry)
		}
	}
	// Retiring a generation while a stable slot still points into it removes the
	// target under the next dial. The GUI sends every slot, but keep the core
	// invariant explicit so a partial/buggy request cannot turn into an
	// intermittent chain disconnect.
	retire := int(in.GetRetireGeneration())
	if retire > 0 && retire != generation {
		for _, existing := range box.Outbound().Outbounds() {
			asSlot, isSlot := existing.(*slot.Slot)
			if !isSlot {
				continue
			}
			targetGeneration, generated := generationOfTag(asSlot.Now())
			if generated && targetGeneration == retire && !retargetedSlots[asSlot.Tag()] {
				return nil, E.New("swap: slot ", asSlot.Tag(), " still points at ", asSlot.Now(),
					", which this request retires; retarget it explicitly")
			}
		}
	}
	plan.retargets = append(append(tails, bypass...), rest...)
	return plan, nil
}

// checkGenerationTag refuses a tag that is missing, carries no generation, belongs
// to another generation, or is already taken — by the instance or by an earlier
// entry of the same request. The "already taken" half is what protects the live
// tunnel: Create with an existing tag closes and replaces the outbound behind it,
// so a request naming a stable slot or a running tag would cut the traffic it is
// supposed to be moving. Everything a swap creates must therefore be
// generation-suffixed, which the generator guarantees for all of its own tags.
func checkGenerationTag(box *boxbox.Box, tag string, generation int, kind string, seen map[string]bool) error {
	if tag == "" {
		return E.New("swap: ", kind, " without a tag")
	}
	found, ok := generationOfTag(tag)
	if !ok {
		return E.New("swap: ", kind, " ", tag, " carries no generation suffix")
	}
	if found != generation {
		return E.New("swap: ", kind, " ", tag, " belongs to generation ", found,
			", not ", generation)
	}
	if seen[tag] {
		return E.New("swap: ", kind, " ", tag, " appears twice in the request")
	}
	// Covers endpoints too: OutboundManager.Outbound falls through to them.
	if _, exists := box.Outbound().Outbound(tag); exists {
		return E.New("swap: ", kind, " ", tag, " already exists")
	}
	seen[tag] = true
	return nil
}

// createGeneration creates the plan's endpoints and then its outbounds, and
// reports what it got as far as, so a failure can be unwound exactly.
func createGeneration(box *boxbox.Box, plan *swapPlan) ([]generationMember, error) {
	created := make([]generationMember, 0, len(plan.endpoints)+len(plan.outbounds))
	factory := box.LogFactory()

	for _, endpoint := range plan.endpoints {
		// The inbound context with the tag is what the fork's own box.New passes
		// when it creates endpoints; some of them read their own tag from it.
		endpointCtx := adapter.WithContext(box.Context(), &adapter.InboundContext{Outbound: endpoint.Tag})
		err := box.Endpoint().Create(endpointCtx, box.Router(),
			factory.NewLogger(F.ToString("endpoint/", endpoint.Type, "[", endpoint.Tag, "]")),
			endpoint.Tag, endpoint.Type, endpoint.Options)
		if err != nil {
			return created, E.Cause(err, "swap: create endpoint ", endpoint.Tag)
		}
		created = append(created, generationMember{tag: endpoint.Tag, isEndpoint: true})
	}

	for _, outbound := range plan.outbounds {
		outboundCtx := adapter.WithContext(box.Context(), &adapter.InboundContext{Outbound: outbound.Tag})
		err := box.Outbound().Create(outboundCtx, box.Router(),
			factory.NewLogger(F.ToString("outbound/", outbound.Type, "[", outbound.Tag, "]")),
			outbound.Tag, outbound.Type, outbound.Options)
		if err != nil {
			return created, E.Cause(err, "swap: create outbound ", outbound.Tag)
		}
		created = append(created, generationMember{tag: outbound.Tag})
	}
	return created, nil
}

// unwindGeneration removes what one failed call created, newest first, so an
// outbound goes before whatever it detours to. Callers hold lifecycleMu; retireMu
// is taken here so the removes never interleave with a retire's scan of the
// managers (Manager.Remove shifts the slice Outbounds() hands out).
func unwindGeneration(box *boxbox.Box, created []generationMember) {
	retireMu.Lock()
	defer retireMu.Unlock()
	for i := len(created) - 1; i >= 0; i-- {
		member := created[i]
		var err error
		if member.isEndpoint {
			err = box.Endpoint().Remove(member.tag)
		} else {
			err = box.Outbound().Remove(member.tag)
		}
		if err != nil {
			logSwap("[swap] rollback could not remove ", member.tag, ": ", err.Error())
		}
	}
}

// ---- retiring a generation ----

// scheduleRetire retires a generation off the RPC's thread. Even with no drain it
// is a goroutine: closing a tailscale or wireguard endpoint can take seconds, and
// the reply to SwapOutbounds must not wait for it. The goroutine never takes
// lifecycleMu — see retireMu.
func scheduleRetire(box *boxbox.Box, generation int, drain time.Duration) {
	ctx, cancel := context.WithCancel(context.Background())
	handle := &retireHandle{cancel: cancel}

	swapMu.Lock()
	if previous, found := pendingRetire[generation]; found {
		previous.cancel()
	}
	pendingRetire[generation] = handle
	swapMu.Unlock()

	go func() {
		defer func() {
			cancel()
			swapMu.Lock()
			// Only if it is still ours: a newer schedule for the same
			// generation may already have replaced it.
			if pendingRetire[generation] == handle {
				delete(pendingRetire, generation)
			}
			swapMu.Unlock()
		}()

		if drain > 0 && !waitForDrain(ctx, box, generation, drain) {
			return
		}
		if ctx.Err() != nil {
			return
		}

		retireMu.Lock()
		defer retireMu.Unlock()
		// Stop cancels the context and then takes retireMu before it closes the
		// instance, so holding the lock here means one of two things: the box is
		// the one this retire was started for and stays open until the lock is
		// released, or it is already gone and there is nothing to do.
		if ctx.Err() != nil || currentBox() != box {
			return
		}
		retireGeneration(box, generation)
	}()
}

// waitForDrain returns true when the generation is done with: either nothing is
// routed through it any more, or the drain window has run out. False means the
// wait was cancelled and nothing should be retired.
func waitForDrain(ctx context.Context, box *boxbox.Box, generation int, drain time.Duration) bool {
	deadline := time.NewTimer(drain)
	defer deadline.Stop()
	ticker := time.NewTicker(drainPollInterval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return false
		case <-deadline.C:
			return true
		case <-ticker.C:
			if currentBox() != box {
				return false
			}
			// Unknown (no traffic manager) is not zero: then the window runs out.
			if count, known := generationConnections(box, generation); known && count == 0 {
				return true
			}
		}
	}
}

// retireGeneration removes every outbound and endpoint of a generation and closes
// its Xray sidecar. Callers hold retireMu and nothing else: a Remove blocks for as
// long as the outbound's Close does (the outbound manager holds its own lock
// across it), and lifecycleMu must stay free for Stop and the next swap meanwhile.
//
// Every Remove that is started runs to completion; none is abandoned on a timer.
// An abandoned call would still be queued on the manager's lock, and one that
// reached the manager after Stop's Manager.Close would panic — the closed manager
// keeps its tag map but drops its slice. What the budget bounds is how many
// removes are started: past it the rest is left to the sweeper, and since the
// managers delete a tag before closing its object, what was started is gone from
// the managers whatever happens next.
func retireGeneration(box *boxbox.Box, generation int) {
	members := retireOrder(box, generation)
	// Before the outbounds go: once a tag is out of the manager the chain of a live
	// connection can no longer be matched against the generation.
	closed := closeGenerationConnections(box, generation)

	removed := 0
	deadline := time.Now().Add(retireBudget)
	for i, member := range members {
		if time.Now().After(deadline) {
			logSwap("[swap] generation ", generation, " retire ran out of time with ",
				len(members)-i, " left; the sweeper will finish it")
			break
		}
		remove := box.Outbound().Remove
		if member.isEndpoint {
			remove = box.Endpoint().Remove
		}
		startedAt := time.Now()
		err := remove(member.tag)
		if took := time.Since(startedAt); took >= slowCloseNotice {
			logSwap("[swap] generation ", generation, " close of ", member.tag, " took ", took.Milliseconds(), " ms")
		}
		if err != nil {
			// The manager refuses before changing its indexes, so a dependency
			// refusal remains visible to the sweeper after the dependent goes away.
			logSwap("[swap] generation ", generation, " could not remove ", member.tag, ": ", err.Error())
			continue
		}
		removed++
	}

	closeXrayGeneration(generation)
	logSwap("[swap] generation ", generation, " retired: ", removed, " outbounds, ",
		closed, " connections closed")
}

// ---- the sweeper ----

// A generation whose retire never completed would leak its outbounds for the rest
// of the session, and with them their connections and memory. Once a minute,
// anything older than the live generation that nobody is waiting on is removed.
func init() {
	go func() {
		ticker := time.NewTicker(sweepInterval)
		defer ticker.Stop()
		for range ticker.C {
			sweepOrphanGenerations()
		}
	}()
}

func sweepOrphanGenerations() {
	box := currentBox()
	if box == nil {
		return
	}
	live := liveGeneration()
	if live <= 0 {
		// Nothing runs, or the instance has no generations (adoptStartGeneration).
		return
	}

	// retireMu first: it keeps the instance open for the whole sweep (Stop waits
	// for it) and keeps this from interleaving with a retire. The scan of the
	// managers happens outside swapMu, so a Remove that is inside a slow Close —
	// the outbound manager holds its lock across the close — cannot stall
	// liveGeneration() and with it the next SwapOutbounds.
	retireMu.Lock()
	defer retireMu.Unlock()
	if currentBox() != box || liveGeneration() != live {
		return
	}
	swapMu.Lock()
	pending := make(map[int]bool, len(pendingRetire))
	for generation := range pendingRetire {
		pending[generation] = true
	}
	swapMu.Unlock()

	for generation := range liveGenerations(box) {
		// Only older ones: a generation above the live number is a swap in
		// flight, not a leftover. A pending one has a retire waiting for its
		// drain and will be taken care of by it.
		if generation >= live || pending[generation] {
			continue
		}
		logSwap("[swap] orphan generation ", generation, " retired")
		retireGeneration(box, generation)
	}
}

// ---- ReplaceRules ----

// ReplaceRules swaps the route and DNS rules of the running instance without a
// restart. Phase B of the design: it needs Router.ReplaceRules in the sing-box
// fork, which is why this can report that it is unavailable. The GUI falls back to
// a full restart on any error string.
func (s *server) ReplaceRules(ctx context.Context, in *gen.ReplaceRulesReq) (out *gen.ErrorResp, _ error) {
	lifecycleMu.Lock()
	defer lifecycleMu.Unlock()

	out = &gen.ErrorResp{Error: To("")}
	box := currentBox()
	if box == nil {
		out.Error = To(errInstanceNotRunning.Error())
		return
	}
	if err := replaceRules(box, in.GetRouteRules(), in.GetDnsRules()); err != nil {
		out.Error = To(err.Error())
	}
	return
}
