package main

import (
	"ThroneCore/gen"
	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/boxdns"
	"ThroneCore/internal/boxmain"
	"ThroneCore/internal/process"
	"ThroneCore/internal/sys"
	"ThroneCore/internal/wg"
	"ThroneCore/internal/xray"
	"ThroneCore/test_utils"
	"context"
	"errors"
	"fmt"
	"log"
	"net/netip"
	"os"
	"runtime"
	"strings"
	"sync"
	"time"

	"github.com/google/shlex"
	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	"github.com/sagernet/sing/common/control"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/service"
	"github.com/xtls/xray-core/core"
)

// Serializes Start against Stop: the dispatcher gives every request its own goroutine.
var lifecycleMu sync.Mutex

// Guards the instance pointers. Never held across a Create/Start, so the pollers
// do not block behind a profile start.
var stateMu sync.RWMutex

var boxInstance *boxbox.Box
var instanceCancel context.CancelFunc

// v2: hot swap — one entry per live generation of the profile's Xray sidecar.
// SwapOutbounds brings the new generation's sidecar up beside the old one and
// retires the old one only after the slots have moved, so a connection that is
// still draining keeps the sidecar it was dialed through. Without a swap there is
// exactly one entry, generation 1, and everything below behaves as it did when
// these were three plain globals.
type xrayGeneration struct {
	generation int
	// Exactly one is set, both covering the single merged sidecar: instance when
	// eager, gate when the profile asked it to stay cold.
	instance *core.Instance
	gate     *xray.Gate
	// One gate per opaque full config; never merged into the sidecar above.
	fullGates []*xray.Gate
}

var xrayGenerations []*xrayGeneration

// Reached only from Start/Stop, i.e. always under lifecycleMu.
var extraProcess *process.Process
var needUnsetDNS bool
var debug bool

var errInstanceNotRunning = errors.New("Instance is not running")

func currentBox() *boxbox.Box {
	stateMu.RLock()
	defer stateMu.RUnlock()
	return boxInstance
}

func currentInstance() (*boxbox.Box, context.CancelFunc) {
	stateMu.RLock()
	defer stateMu.RUnlock()
	return boxInstance, instanceCancel
}

func setBoxInstance(box *boxbox.Box, cancel context.CancelFunc) {
	stateMu.Lock()
	defer stateMu.Unlock()
	boxInstance, instanceCancel = box, cancel
}

// gracefulShutdown is the best-effort teardown for the abrupt exit paths: an
// IPC drop, the parent dying and a watchdog panic all end in log.Fatal or
// os.Exit, which skip every deferred call — so the undoing Stop() would do
// (system DNS, the extra process, the box, Xray sidecars) has to run here
// explicitly (V2-101 / X-H2). No lifecycleMu: the process is on its way out and
// must not deadlock against a handler that is mid-Start; sync.Once keeps the
// pieces from running twice when several exit paths race.
var shutdownOnce sync.Once

func gracefulShutdown() {
	shutdownOnce.Do(func() {
		box, cancel := currentInstance()
		if needUnsetDNS && box != nil {
			needUnsetDNS = false
			if err := sys.SetSystemDNS("Empty", box.Network().InterfaceMonitor()); err != nil {
				log.Println("Failed to unset system DNS:", err)
			}
		}
		if box != nil {
			setBoxInstance(nil, nil)
			box.CloseWithTimeout(cancel, time.Second*2, log.Println, true)
		}
		if extraProcess != nil {
			extraProcess.Stop()
			extraProcess = nil
		}
		closeXray()
		resetSwapState()
	})
}

// v2: hot swap — returns the entry for a generation, creating it if this is the
// first thing that generation publishes. Callers hold stateMu.
func xrayGenerationLocked(generation int) *xrayGeneration {
	for _, entry := range xrayGenerations {
		if entry.generation == generation {
			return entry
		}
	}
	entry := &xrayGeneration{generation: generation}
	xrayGenerations = append(xrayGenerations, entry)
	return entry
}

func setXray(generation int, instance *core.Instance, gate *xray.Gate) {
	stateMu.Lock()
	defer stateMu.Unlock()
	entry := xrayGenerationLocked(generation)
	entry.instance, entry.gate = instance, gate
}

func setXrayFullGates(generation int, gates []*xray.Gate) {
	stateMu.Lock()
	defer stateMu.Unlock()
	xrayGenerationLocked(generation).fullGates = gates
}

// Shorter than the configs the profile brought: a gated instance is absent
// between activations.
func liveXrayInstances() []*core.Instance {
	stateMu.RLock()
	generations := make([]xrayGeneration, 0, len(xrayGenerations))
	for _, entry := range xrayGenerations {
		generations = append(generations, *entry)
	}
	stateMu.RUnlock()

	var instances []*core.Instance
	for _, entry := range generations {
		if entry.instance != nil {
			instances = append(instances, entry.instance)
		} else if entry.gate != nil {
			if live := entry.gate.Instance(); live != nil {
				instances = append(instances, live)
			}
		}
		for _, fullGate := range entry.fullGates {
			if live := fullGate.Instance(); live != nil {
				instances = append(instances, live)
			}
		}
	}
	return instances
}

type server struct {
	gen.UnimplementedLibcoreServiceServer
}

// To returns a pointer to the given value.
func To[T any](v T) *T {
	return &v
}

// How long the egress keeps pointing at the adapter it already has after the
// default route disappears. Windows drops and restores that route for a second
// at a time - a link renegotiating, a virtual adapter coming up - and handing
// Xray an empty interface makes it refuse every connection until the next
// network event arrives. Riding out a gap this short costs nothing: the adapter
// it still points at is the one that is coming back.
const egressDropGrace = 5 * time.Second

var egressDrop struct {
	sync.Mutex
	timer *time.Timer
}

// The mark is unaffected by a route move and carries over unchanged.
func setXrayEgress(name string) {
	for _, inst := range liveXrayInstances() {
		inst.SetEgress(name, autoRedirectMark.Load())
	}
}

// Keeps the live Xray instance's egress on the current default route as the network
// changes. Test instances are short-lived and set theirs once, so are not tracked.
func init() {
	m := boxdns.DnsManagerInstance
	if m == nil || m.Monitor == nil {
		return
	}
	m.Monitor.RegisterCallback(func(ifc *control.Interface, _ int) {
		egressDrop.Lock()
		// Any news at all cancels a pending "no route" - including another
		// report of no route, which restarts the wait rather than shortening it.
		if egressDrop.timer != nil {
			egressDrop.timer.Stop()
			egressDrop.timer = nil
		}
		if ifc == nil {
			egressDrop.timer = time.AfterFunc(egressDropGrace, func() {
				// Read again rather than trusting the report the timer was
				// started from: the route may be back without a callback having
				// reached us yet.
				if boxdns.DefaultInterface() == nil {
					setXrayEgress("")
				}
			})
			egressDrop.Unlock()
			return
		}
		egressDrop.Unlock()
		// The callback's interface is fresher than currentEgress would report here.
		setXrayEgress(ifc.Name)
	})
}

// One Xray instance per opaque full config, wired to the current egress conditions.
// On failure the started ones are torn down; on success the caller must close them.
func startXrayFullConfigs(configs []string) ([]*core.Instance, error) {
	instances := make([]*core.Instance, 0, len(configs))
	for _, cfg := range configs {
		inst, err := xray.CreateXrayInstance(cfg)
		if err != nil {
			closeXrayInstances(instances)
			return nil, err
		}
		inst.SetEgress(currentEgress())
		if err := inst.Start(); err != nil {
			_ = inst.Close()
			closeXrayInstances(instances)
			return nil, err
		}
		instances = append(instances, inst)
	}
	return instances, nil
}

// Tears down whichever live sidecars the profile brought up, gated or eager, of
// every generation. Slots are cleared before the close so no reader picks up a
// pointer that is going away.
func closeXray() {
	stateMu.Lock()
	generations := xrayGenerations
	xrayGenerations = nil
	stateMu.Unlock()

	for _, entry := range generations {
		closeXrayGenerationEntry(entry)
	}
}

// v2: hot swap — tears down one generation's sidecars and forgets it. Unknown
// generations (a profile that brought no Xray) are a no-op.
func closeXrayGeneration(generation int) {
	stateMu.Lock()
	var entry *xrayGeneration
	remaining := xrayGenerations[:0]
	for _, candidate := range xrayGenerations {
		if candidate.generation == generation {
			entry = candidate
			continue
		}
		remaining = append(remaining, candidate)
	}
	xrayGenerations = remaining
	stateMu.Unlock()

	if entry != nil {
		closeXrayGenerationEntry(entry)
	}
}

// Unpublished by the caller first, so no reader picks up a pointer that is
// going away.
func closeXrayGenerationEntry(entry *xrayGeneration) {
	if entry.gate != nil {
		entry.gate.Close()
	}
	for _, fullGate := range entry.fullGates {
		fullGate.Close()
	}
	if entry.instance != nil {
		entry.instance.Close()
	}
}

// On failure the gates already opened are torn down; on success closeXray owns them.
func startXrayFullGates(configs []string, idle time.Duration, prepare func(*core.Instance) error) ([]*xray.Gate, error) {
	if len(configs) == 0 {
		return nil, nil
	}
	gates := make([]*xray.Gate, len(configs))
	errs := make([]error, len(configs))

	unwind := func() {
		for _, opened := range gates {
			if opened != nil {
				opened.Close()
			}
		}
	}

	// Alone, not in the fan-out below: validating a geoip/geosite config loads the
	// geo tables the rest then share, so parallelizing it races to load them all.
	gates[0], errs[0] = xray.StartGate(configs[0], idle, prepare)
	if errs[0] != nil {
		return nil, errs[0]
	}

	workers := runtime.NumCPU()
	if workers < 1 {
		workers = 1
	}
	slots := make(chan struct{}, workers)
	var wg sync.WaitGroup
	for i := 1; i < len(configs); i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			slots <- struct{}{}
			defer func() { <-slots }()
			gates[i], errs[i] = xray.StartGate(configs[i], idle, prepare)
		}()
	}
	wg.Wait()

	for _, err := range errs {
		if err == nil {
			continue
		}
		unwind()
		return nil, err
	}
	return gates, nil
}

func closeXrayInstances(instances []*core.Instance) {
	for _, inst := range instances {
		_ = inst.Close()
	}
}

// A throwaway core stack for one batch: a test box plus any Xray sidecars its
// outbounds dial into. close tears them down in reverse order.
type testEnv struct {
	box   *boxbox.Box
	tags  []string
	close func()
}

// `current` measures the running instance instead of building one, and owns nothing.
func prepareTestEnv(current bool, needXray bool, xrayConfig string, xrayFullConfigs []string,
	coreConfig string, tags []string, useDefaultOutbound bool) (*testEnv, error) {

	if current {
		box := currentBox()
		if box == nil {
			return nil, errInstanceNotRunning
		}
		// Without a "proxy" outbound there is nothing named to measure.
		outTags := tags
		if _, exists := box.Outbound().Outbound("proxy"); exists {
			outTags = []string{"proxy"}
		} else {
			useDefaultOutbound = true
		}
		if useDefaultOutbound {
			outTags = []string{box.Outbound().Default().Tag()}
		}
		return &testEnv{box: box, tags: outTags, close: func() {}}, nil
	}

	var cleanups []func()
	unwind := func() {
		for i := len(cleanups) - 1; i >= 0; i-- {
			cleanups[i]()
		}
	}

	if needXray {
		instance, err := xray.CreateXrayInstance(xrayConfig)
		if err != nil {
			unwind()
			return nil, err
		}
		// Egress only (no DNS): keep test egress off an active TUN, both the
		// route it would take and the auto_redirect that would pull it back
		// in regardless of route. See Start().
		instance.SetEgress(currentEgress())
		if err = instance.Start(); err != nil {
			_ = instance.Close()
			unwind()
			return nil, err
		}
		cleanups = append(cleanups, func() { _ = instance.Close() })
	}

	fullXray, err := startXrayFullConfigs(xrayFullConfigs)
	if err != nil {
		unwind()
		return nil, err
	}
	cleanups = append(cleanups, func() { closeXrayInstances(fullXray) })

	box, cancel, err := boxmain.Create([]byte(coreConfig))
	if err != nil {
		unwind()
		return nil, err
	}
	cleanups = append(cleanups, func() {
		box.CloseWithTimeout(cancel, 2*time.Second, log.Println, false)
	})

	outTags := tags
	if useDefaultOutbound {
		outTags = []string{box.Outbound().Default().Tag()}
	}
	return &testEnv{box: box, tags: outTags, close: unwind}, nil
}

func speedTestResultToProto(res test_utils.SpeedTestResult) *gen.SpeedTestResult {
	errStr := ""
	if res.Error != nil {
		errStr = res.Error.Error()
	}
	return &gen.SpeedTestResult{
		DlSpeed:       To(res.DlSpeed),
		UlSpeed:       To(res.UlSpeed),
		Latency:       To(res.Latency),
		OutboundTag:   To(res.Tag),
		Error:         To(errStr),
		ServerName:    To(res.ServerName),
		ServerCountry: To(res.ServerCountry),
		Cancelled:     To(res.Cancelled),
		DlBytes:       To(res.DlBytes),
		UlBytes:       To(res.UlBytes),
		// v2: numeric rates for the pipeline's speed floor.
		DlBps: To(res.DlBps),
		UlBps: To(res.UlBps),
	}
}

func (s *server) Start(ctx context.Context, in *gen.LoadConfigReq) (out *gen.ErrorResp, _ error) {
	lifecycleMu.Lock()
	defer lifecycleMu.Unlock()

	var err error

	defer func() {
		out = &gen.ErrorResp{}
		if err != nil {
			out.Error = To(err.Error())
			setBoxInstance(nil, nil)
			autoRedirectMark.Store(0)
		}
	}()

	if debug {
		log.Println("Start:", *in.CoreConfig)
		if in.XrayConfig != nil {
			log.Println("Start Xray:", *in.XrayConfig)
		}
	}

	if currentBox() != nil {
		err = errors.New("instance already started")
		return
	}

	if *in.NeedExtraProcess {
		args, e := shlex.Split(in.GetExtraProcessArgs())
		if e != nil {
			err = E.Cause(e, "Failed to parse args")
			return
		}
		var extraConfPath, extraCleanupPath string
		if in.ExtraProcessConf != nil {
			// The Core creates it in a fresh random temp file that cannot be hijacked by
			// symlink tricks even when elevated. See CreateExtraConfig.
			extraConfPath, extraCleanupPath, e = process.CreateExtraConfig(*in.ExtraProcessConf)
			if e != nil {
				err = E.Cause(e, "Failed to create extra.conf")
				return
			}
			for idx, arg := range args {
				if strings.Contains(arg, "%s") {
					args[idx] = fmt.Sprintf(arg, extraConfPath)
					break
				}
			}
		}

		extraProcess = process.NewProcess(*in.ExtraProcessPath, args, *in.ExtraNoOut)
		extraProcess.SetCleanupPath(extraCleanupPath)
		err = extraProcess.Start()
		if err != nil {
			return
		}
	}

	autoRedirectMark.Store(autoRedirectMarkFor([]byte(in.GetCoreConfig())))

	// v2: hot swap — the sidecar is now owned by a generation. A profile starts at
	// generation 1 (the GUI resets its counter on Start) and every SwapOutbounds
	// brings up a new one beside it. startXrayGeneration closes whatever it built
	// if any part of the generation fails, so the error paths below are unchanged.
	if e := startXrayGeneration(startGeneration, xrayRequest{
		needXray:        in.GetNeedXray(),
		config:          in.GetXrayConfig(),
		lazyStart:       in.GetXrayLazyStart(),
		idleSeconds:     in.GetXrayIdleSeconds(),
		fullConfigs:     in.GetXrayFullConfigs(),
		fullIdleSeconds: in.GetXrayFullIdleSeconds(),
		dnsAddress:      in.GetXrayOutboundDnsAddress(),
		dnsStrategy:     in.GetXrayOutboundDnsStrategy(),
	}); e != nil {
		err = e
		return
	}

	box, cancel, err := boxmain.Create([]byte(*in.CoreConfig))
	if err != nil {
		if extraProcess != nil {
			extraProcess.Stop()
			extraProcess = nil
		}
		closeXray()
		return
	}
	setBoxInstance(box, cancel)

	if runtime.GOOS == "darwin" && in.GetTunIpv4Cidr() != "" {
		stopAllCores := func() {
			box.CloseWithTimeout(cancel, time.Second*2, log.Println, true)
			setBoxInstance(nil, nil)
			if extraProcess != nil {
				extraProcess.Stop()
				extraProcess = nil
			}
			closeXray()
		}

		tunCIDR := in.GetTunIpv4Cidr()
		tunPrefix, parseErr := netip.ParsePrefix(tunCIDR)
		if parseErr != nil || !tunPrefix.Addr().Is4() {
			err = fmt.Errorf("invalid tun_ipv4_cidr %q", tunCIDR)
			stopAllCores()
			return
		}

		tunDNS := tunPrefix.Addr().Next()
		if !tunDNS.IsValid() || !tunDNS.Is4() {
			err = fmt.Errorf("got invalid DNS IP from tun_ipv4_cidr: %s", tunDNS)
			stopAllCores()
			return
		}

		if err := sys.SetSystemDNS(tunDNS.String(), box.Network().InterfaceMonitor()); err != nil {
			log.Println("Failed to set system DNS:", err)
		}

		needUnsetDNS = true
	}

	// v2: hot swap — tells the sweeper which generation is the live one.
	adoptStartGeneration(box)

	return
}

func (s *server) Stop(ctx context.Context, in *gen.EmptyReq) (out *gen.ErrorResp, _ error) {
	lifecycleMu.Lock()
	defer lifecycleMu.Unlock()

	var err error

	defer func() {
		out = &gen.ErrorResp{}
		if err != nil {
			out.Error = To(err.Error())
		}
	}()

	// v2: hot swap — cancel the pending retires before anything is torn down, then
	// take retireMu: a retire that is already removing outbounds holds it for its
	// whole remove loop, so this waits for that loop instead of racing it (a
	// Remove reaching the manager after Manager.Close panics). A retire still in
	// its drain wait sees the cancel and never takes the lock. Held to the end so
	// a retire that gets the lock afterwards finds no instance and gives up.
	cancelPendingRetires()
	retireMu.Lock()
	defer retireMu.Unlock()

	box, cancel := currentInstance()
	if box == nil {
		resetSwapState()
		return
	}

	if needUnsetDNS {
		needUnsetDNS = false
		err := sys.SetSystemDNS("Empty", box.Network().InterfaceMonitor())
		if err != nil {
			log.Println("Failed to unset system DNS:", err)
		}
	}
	// Unpublished first, so a poll mid-teardown sees no instance rather than a dying one.
	setBoxInstance(nil, nil)
	box.CloseWithTimeout(cancel, time.Second*2, log.Println, true)

	if extraProcess != nil {
		extraProcess.Stop()
		extraProcess = nil
	}

	closeXray()
	// v2: hot swap — every generation went down with the box and the sidecars.
	resetSwapState()
	// The Tun and its nftables rules went down with the box above, so test
	// instances started from here on must not carry the exemption mark.
	autoRedirectMark.Store(0)

	return
}

func (s *server) CheckConfig(ctx context.Context, in *gen.LoadConfigReq) (out *gen.ErrorResp, _ error) {
	out = &gen.ErrorResp{}
	// boxmain.Check can panic on malformed configs; unrecovered it reaches main()'s
	// os.Exit(0) and kills the core. Stack to the log, panic value to the wire.
	defer func() {
		if r := recover(); r != nil {
			buf := make([]byte, 4096)
			n := runtime.Stack(buf, false)
			log.Printf("CheckConfig panic: %v\n%s", r, buf[:n])
			out.Error = To(fmt.Sprintf("CheckConfig panic: %v", r))
		}
	}()
	if in.GetNeedXray() {
		// Xray-format configs can't be validated by sing-box; hand them to the
		// Xray core instead.
		if err := xray.CheckXrayConfig(in.GetXrayConfig()); err != nil {
			out.Error = To(err.Error())
		}
		return
	}
	err := boxmain.Check([]byte(*in.CoreConfig))
	if err != nil {
		out.Error = To(err.Error())
	}
	return
}

func (s *server) Test(ctx context.Context, in *gen.TestReq) (*gen.TestResp, error) {
	env, err := prepareTestEnv(in.GetTestCurrent(), in.GetNeedXray(), in.GetXrayConfig(),
		in.XrayFullConfigs, in.GetConfig(), in.OutboundTags, in.GetUseDefaultOutbound())
	if err != nil {
		if errors.Is(err, errInstanceNotRunning) {
			return &gen.TestResp{Results: []*gen.URLTestResp{{
				OutboundTag: To("proxy"),
				LatencyMs:   To(int32(0)),
				Error:       To(err.Error()),
			}}}, nil
		}
		return nil, err
	}
	defer env.close()

	// A muxed config needs a warm connection; the live instance already is one.
	twice := !in.GetTestCurrent()
	results := test_utils.BatchURLTest(test_utils.TestContext(), env.box, env.tags, in.GetUrl(),
		int(in.GetMaxConcurrency()), twice, time.Duration(in.GetTestTimeoutMs())*time.Millisecond)

	res := make([]*gen.URLTestResp, 0, len(results))
	for idx, data := range results {
		errStr := ""
		if data.Error != nil {
			errStr = data.Error.Error()
		}
		res = append(res, &gen.URLTestResp{
			OutboundTag: To(env.tags[idx]),
			LatencyMs:   To(int32(data.Duration.Milliseconds())),
			Error:       To(errStr),
		})
	}

	return &gen.TestResp{Results: res}, nil
}

func (s *server) StopTest(ctx context.Context, in *gen.EmptyReq) (*gen.EmptyResp, error) {
	test_utils.CancelTests()

	return &gen.EmptyResp{}, nil
}

func (s *server) QueryURLTest(ctx context.Context, in *gen.EmptyReq) (out *gen.QueryURLTestResponse, _ error) {
	results := test_utils.URLReporter.Results()
	out = &gen.QueryURLTestResponse{}
	for _, r := range results {
		errStr := ""
		if r.Error != nil {
			errStr = r.Error.Error()
		}
		out.Results = append(out.Results, &gen.URLTestResp{
			OutboundTag: To(r.Tag),
			LatencyMs:   To(int32(r.Duration.Milliseconds())),
			Error:       To(errStr),
		})
	}
	return
}

func (s *server) IPTest(ctx context.Context, in *gen.IPTestRequest) (*gen.IPTestResp, error) {
	// Always builds its own box: there is no test-current variant of an IP test.
	env, err := prepareTestEnv(false, in.GetNeedXray(), in.GetXrayConfig(),
		in.XrayFullConfigs, in.GetConfig(), in.OutboundTags, in.GetUseDefaultOutbound())
	if err != nil {
		return nil, err
	}
	defer env.close()

	timeout := time.Duration(in.GetTestTimeoutMs()) * time.Millisecond
	results := test_utils.BatchIPTest(test_utils.TestContext(), env.box, env.tags,
		int(in.GetMaxConcurrency()), timeout)

	res := make([]*gen.IPTestRes, 0, len(results))
	for idx, data := range results {
		errStr := ""
		if data.Error != nil {
			errStr = data.Error.Error()
		}
		res = append(res, &gen.IPTestRes{
			OutboundTag: To(env.tags[idx]),
			Ip:          To(data.Result.IP),
			CountryCode: To(data.Result.CountryCode),
			Error:       To(errStr),
		})
	}
	return &gen.IPTestResp{Results: res}, nil
}

func (s *server) QueryIPTest(ctx context.Context, in *gen.EmptyReq) (out *gen.QueryIPTestResponse, _ error) {
	results := test_utils.IPReporter.Results()
	out = &gen.QueryIPTestResponse{}
	for _, r := range results {
		errStr := ""
		if r.Error != nil {
			errStr = r.Error.Error()
		}
		out.Results = append(out.Results, &gen.IPTestRes{
			OutboundTag: To(r.Tag),
			Ip:          To(r.Result.IP),
			CountryCode: To(r.Result.CountryCode),
			Error:       To(errStr),
		})
	}
	return
}

func serviceSpecFromRequest(in *gen.ServiceTestRequest) test_utils.ServiceCheckSpec {
	spec := test_utils.ServiceCheckSpec{
		Name:           in.GetCheckName(),
		URL:            in.GetUrl(),
		Method:         in.GetMethod(),
		Body:           in.GetBody(),
		DefaultVerdict: in.GetDefaultVerdict(),
	}
	for _, rule := range in.Rules {
		spec.Rules = append(spec.Rules, test_utils.ServiceRule{
			Match:   rule.GetMatch(),
			Value:   rule.GetValue(),
			Header:  rule.GetHeader(),
			Verdict: rule.GetVerdict(),
		})
	}
	// Headers arrive flattened as "Name: value"; a value may itself contain a
	// colon, so only the first one separates.
	for _, header := range in.Headers {
		name, value, found := strings.Cut(header, ":")
		if !found {
			continue
		}
		if spec.Headers == nil {
			spec.Headers = make(map[string]string)
		}
		spec.Headers[strings.TrimSpace(name)] = strings.TrimSpace(value)
	}
	return spec
}

func serviceResultToProto(tag string, data *test_utils.ServiceTestResult) *gen.ServiceTestRes {
	errStr := ""
	if data.Error != nil {
		errStr = data.Error.Error()
	}
	return &gen.ServiceTestRes{
		OutboundTag: To(tag),
		Verdict:     To(data.Verdict),
		MatchedRule: To(data.MatchedRule),
		Status:      To(int32(data.Status)),
		LatencyMs:   To(data.Duration.Milliseconds()),
		Error:       To(errStr),
	}
}

func (s *server) ServiceTest(ctx context.Context, in *gen.ServiceTestRequest) (*gen.ServiceTestResp, error) {
	env, err := prepareTestEnv(false, in.GetNeedXray(), in.GetXrayConfig(),
		in.XrayFullConfigs, in.GetConfig(), in.OutboundTags, in.GetUseDefaultOutbound())
	if err != nil {
		return nil, err
	}
	defer env.close()

	timeout := time.Duration(in.GetTestTimeoutMs()) * time.Millisecond
	results := test_utils.BatchServiceTest(test_utils.TestContext(), env.box, env.tags,
		serviceSpecFromRequest(in), int(in.GetMaxConcurrency()), timeout)

	res := make([]*gen.ServiceTestRes, 0, len(results))
	for idx, data := range results {
		res = append(res, serviceResultToProto(env.tags[idx], data))
	}
	return &gen.ServiceTestResp{Results: res}, nil
}

func (s *server) QueryServiceTest(ctx context.Context, in *gen.EmptyReq) (out *gen.QueryServiceTestResponse, _ error) {
	out = &gen.QueryServiceTestResponse{}
	for _, r := range test_utils.ServiceReporter.Results() {
		out.Results = append(out.Results, serviceResultToProto(r.Tag, r))
	}
	return
}

func (s *server) QueryStats(ctx context.Context, in *gen.EmptyReq) (out *gen.QueryStatsResp, err error) {
	out = &gen.QueryStatsResp{}
	out.Ups = make(map[string]int64)
	out.Downs = make(map[string]int64)
	if box := currentBox(); box != nil {
		trafficManager := service.PtrFromContext[trafficcontrol.Manager](box.Context())
		if trafficManager != nil {
			outbounds := service.FromContext[adapter.OutboundManager](box.Context())
			if outbounds == nil {
				log.Println("Failed to get outbound manager")
				err = E.New("nil outbound manager")
				return
			}
			endpoints := service.FromContext[adapter.EndpointManager](box.Context())
			if endpoints == nil {
				log.Println("Failed to get endpoint manager")
				err = E.New("nil endpoint manager")
				return
			}
			for _, ob := range outbounds.Outbounds() {
				u, d := trafficManager.TotalOutbound(ob.Tag())
				out.Ups[ob.Tag()] = u
				out.Downs[ob.Tag()] = d
			}
			for _, ep := range endpoints.Endpoints() {
				u, d := trafficManager.TotalOutbound(ep.Tag())
				out.Ups[ep.Tag()] = u
				out.Downs[ep.Tag()] = d
			}
		}
	}
	return
}

// connMetaToProto maps one tracker's metadata into the wire type. Shared by the
// active and closed lists so both carry identical, enriched fields.
func connMetaToProto(c *trafficcontrol.TrackerMetadata) *gen.ConnectionMetaData {
	process := ""
	processPath := ""
	if c.Metadata.ProcessInfo != nil {
		processPath = c.Metadata.ProcessInfo.ProcessPath
		spl := strings.Split(processPath, string(os.PathSeparator))
		process = spl[len(spl)-1]
	}
	var closedAt int64
	if !c.ClosedAt.IsZero() {
		closedAt = c.ClosedAt.UnixMilli()
	}
	return &gen.ConnectionMetaData{
		Id:          To(c.ID.String()),
		CreatedAt:   To(c.CreatedAt.UnixMilli()),
		Upload:      To(c.Upload.Load()),
		Download:    To(c.Download.Load()),
		Outbound:    To(c.Outbound),
		Network:     To(c.Metadata.Network),
		Dest:        To(c.Metadata.Destination.String()),
		Protocol:    To(c.Metadata.Protocol),
		Domain:      To(c.Metadata.Domain),
		Process:     To(process),
		ProcessPath: To(processPath),
		Chain:       c.Chain,
		ClosedAt:    To(closedAt),
	}
}

// Live connections plus the recently-closed ring, so accounting does not lose one
// that closed between polls. Non-draining; the client dedups by id.
func (s *server) QueryConnections(ctx context.Context, in *gen.EmptyReq) (*gen.QueryConnectionsResp, error) {
	box := currentBox()
	if box == nil {
		return &gen.QueryConnectionsResp{}, nil
	}
	tm := service.PtrFromContext[trafficcontrol.Manager](box.Context())
	if tm == nil {
		return &gen.QueryConnectionsResp{}, errors.New("no traffic manager found")
	}

	active := make([]*gen.ConnectionMetaData, 0)
	for _, c := range tm.Connections() {
		active = append(active, connMetaToProto(c))
	}
	closed := make([]*gen.ConnectionMetaData, 0)
	for _, c := range tm.ClosedConnections() {
		closed = append(closed, connMetaToProto(c))
	}
	return &gen.QueryConnectionsResp{Active: active, Closed: closed}, nil
}

func (s *server) IsPrivileged(ctx context.Context, _ *gen.EmptyReq) (*gen.IsPrivilegedResponse, error) {
	if runtime.GOOS == "windows" {
		return &gen.IsPrivilegedResponse{
			HasPrivilege: To(false),
		}, nil
	}

	return &gen.IsPrivilegedResponse{HasPrivilege: To(os.Geteuid() == 0)}, nil
}

func (s *server) SpeedTest(ctx context.Context, in *gen.SpeedTestRequest) (*gen.SpeedTestResponse, error) {
	if !*in.TestDownload && !*in.TestUpload && !*in.SimpleDownload && !*in.OnlyCountry {
		return nil, errors.New("cannot run empty test")
	}

	env, err := prepareTestEnv(in.GetTestCurrent(), in.GetNeedXray(), in.GetXrayConfig(),
		in.XrayFullConfigs, in.GetConfig(), in.OutboundTags, in.GetUseDefaultOutbound())
	if err != nil {
		if errors.Is(err, errInstanceNotRunning) {
			return &gen.SpeedTestResponse{Results: []*gen.SpeedTestResult{{
				OutboundTag: To("proxy"),
				Error:       To(err.Error()),
			}}}, nil
		}
		return nil, err
	}
	defer env.close()

	results := test_utils.BatchSpeedTest(test_utils.TestContext(), env.box, env.tags,
		*in.TestDownload, *in.TestUpload, *in.SimpleDownload, *in.SimpleDownloadAddr,
		time.Duration(*in.TimeoutMs)*time.Millisecond, *in.OnlyCountry, *in.CountryConcurrency)

	res := make([]*gen.SpeedTestResult, 0, len(results))
	for _, data := range results {
		res = append(res, speedTestResultToProto(*data))
	}

	return &gen.SpeedTestResponse{Results: res}, nil
}

func (s *server) QuerySpeedTest(context.Context, *gen.EmptyReq) (*gen.QuerySpeedTestResponse, error) {
	res, isRunning := test_utils.SpTQuerier.Result()
	return &gen.QuerySpeedTestResponse{
		Result:    speedTestResultToProto(res),
		IsRunning: To(isRunning),
	}, nil
}

func (s *server) QueryCountryTest(ctx context.Context, _ *gen.EmptyReq) (out *gen.QueryCountryTestResponse, _ error) {
	results := test_utils.CountryResults.Results()
	out = &gen.QueryCountryTestResponse{}
	for _, res := range results {
		out.Results = append(out.Results, speedTestResultToProto(*res))
	}
	return
}

func (s *server) GenWgKeyPair(ctx context.Context, _ *gen.EmptyReq) (out *gen.GenWgKeyPairResponse, _ error) {
	var res gen.GenWgKeyPairResponse
	privateKey, err := wg.GeneratePrivateKey()
	if err != nil {
		res.Error = To(err.Error())
		return &res, nil
	}
	res.PrivateKey = To(privateKey.String())
	res.PublicKey = To(privateKey.PublicKey().String())
	return &res, nil
}
