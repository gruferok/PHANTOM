// v2: hot swap — tests for retiring a generation whose members are slow to close.
//
// The slow thing in real life is a tailscale or wireguard endpoint, whose Close
// takes seconds. These tests stand in a "slow-close" endpoint whose Close blocks
// until the test lets it go, and assert the two things the design demands of a
// retire: it holds neither lifecycleMu nor the RPC thread while it waits, and
// Stop waits for it rather than closing the managers underneath it (a Remove that
// reaches the manager after Manager.Close panics).
//
// The box is built like internal/slot's tests do — boxbox.New with a registry that
// carries the test endpoint — because boxmain's registry cannot take a test-only
// type. Nothing listens and nothing dials.
package main

import (
	"ThroneCore/gen"
	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/slot"
	"context"
	"net"
	"os"
	"strconv"
	"sync"
	"testing"
	"time"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/adapter/endpoint"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/common/json"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"
)

// ---- the slow-close endpoint ----

// Package-level because the endpoint is built by the registry from JSON, which
// leaves no way to hand it per-test channels. Tests in this package run
// sequentially (none calls t.Parallel).
var slowGate struct {
	sync.Mutex
	// One send per Close that has started, carrying the tag.
	entered chan string
	// Closed by the test to let every blocked (and every later) Close return.
	release chan struct{}
}

func resetSlowGate() {
	slowGate.Lock()
	defer slowGate.Unlock()
	slowGate.entered = make(chan string, 16)
	slowGate.release = make(chan struct{})
}

func releaseSlowCloses() {
	slowGate.Lock()
	defer slowGate.Unlock()
	select {
	case <-slowGate.release:
	default:
		close(slowGate.release)
	}
}

// waitForSlowClose blocks until some slow endpoint has entered Close and
// returns its tag.
func waitForSlowClose(t *testing.T) string {
	t.Helper()
	slowGate.Lock()
	entered := slowGate.entered
	slowGate.Unlock()
	select {
	case tag := <-entered:
		return tag
	case <-time.After(10 * time.Second):
		t.Fatal("no slow close started within 10 s")
		return ""
	}
}

type slowOptions struct{}

type slowEndpoint struct {
	endpoint.Adapter
}

func registerSlowEndpoint(registry *endpoint.Registry) {
	endpoint.Register[slowOptions](registry, "slow-close",
		func(ctx context.Context, router adapter.Router, logger log.ContextLogger, tag string, options slowOptions) (adapter.Endpoint, error) {
			return &slowEndpoint{Adapter: endpoint.NewAdapter("slow-close", tag, []string{N.NetworkTCP}, nil)}, nil
		})
}

func (e *slowEndpoint) Start(stage adapter.StartStage) error { return nil }

func (e *slowEndpoint) Close() error {
	slowGate.Lock()
	entered, release := slowGate.entered, slowGate.release
	slowGate.Unlock()
	entered <- e.Tag()
	<-release
	return nil
}

func (e *slowEndpoint) DialContext(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	return nil, os.ErrInvalid
}

func (e *slowEndpoint) ListenPacket(ctx context.Context, destination M.Socksaddr) (net.PacketConn, error) {
	return nil, os.ErrInvalid
}

// ---- harness ----

func startSlowTestBox(t *testing.T, config string) *boxbox.Box {
	t.Helper()
	resetSlowGate()

	outbounds := include.OutboundRegistry()
	slot.Register(outbounds)
	endpoints := include.EndpointRegistry()
	registerSlowEndpoint(endpoints)
	ctx := boxbox.Context(context.Background(), include.InboundRegistry(), outbounds, endpoints,
		include.DNSTransportRegistry(), include.ServiceRegistry(), include.CertificateProviderRegistry())
	options, err := json.UnmarshalExtendedContext[option.Options](ctx, []byte(config))
	if err != nil {
		t.Fatal("parse config:", err)
	}
	ctx, cancel := context.WithCancel(ctx)
	box, err := boxbox.New(boxbox.Options{Context: ctx, Options: options})
	if err != nil {
		cancel()
		t.Fatal("create box:", err)
	}
	if err = box.Start(); err != nil {
		cancel()
		t.Fatal("start box:", err)
	}
	publishTestBox(t, box, cancel)
	// Registered after the box cleanup, so it runs before it: a box closed with
	// a slow endpoint still inside it must not hang the test.
	t.Cleanup(releaseSlowCloses)
	return box
}

// Generation 1 with one slow endpoint beside the chain. The endpoint is listed
// first by the managers and so retired last, after main@1.
const slowTestConfig = `{
  "log": {"level": "error"},
  "endpoints": [
    {"type": "slow-close", "tag": "slow@1"}
  ],
  "outbounds": [
    {"type": "direct", "tag": "main@1"},
    {"type": "phantom-slot", "tag": "proxy", "target": "main@1"}
  ]
}`

func swapToGeneration(t *testing.T, generation, retire int) {
	t.Helper()
	tag := "main@" + strconv.Itoa(generation)
	resp := swap(t, &gen.SwapOutboundsReq{
		Generation:        To(int32(generation)),
		Outbounds:         []string{`{"type":"direct","tag":"` + tag + `"}`},
		SlotTargets:       []*gen.SlotTarget{{Slot: To("proxy"), Target: To(tag)}},
		InterruptExisting: To(true),
		RetireGeneration:  To(int32(retire)),
	})
	if resp.GetError() != "" {
		t.Fatalf("swap to generation %d failed: %s", generation, resp.GetError())
	}
}

func retirePending(generation int) bool {
	swapMu.Lock()
	defer swapMu.Unlock()
	return pendingRetire[generation] != nil
}

func waitUntilRetireDone(t *testing.T, generation int) {
	t.Helper()
	deadline := time.Now().Add(10 * time.Second)
	for time.Now().Before(deadline) {
		if !retirePending(generation) {
			return
		}
		time.Sleep(20 * time.Millisecond)
	}
	t.Fatalf("the retire of generation %d did not finish", generation)
}

// ---- the tests ----

// While a retire sits in a slow Close it must hold neither lifecycleMu nor
// anything the next swap needs: the design says the retire runs "in a goroutine
// with a timeout, not under lifecycleMu", precisely so a Stop or the next server
// switch is not frozen behind a wireguard teardown.
func TestRetireHoldsNeitherLifecycleMuNorTheNextSwap(t *testing.T) {
	box := startSlowTestBox(t, slowTestConfig)

	swapToGeneration(t, 2, 1)
	if got := waitForSlowClose(t); got != "slow@1" {
		t.Fatalf("the slow close that started is %q, want slow@1", got)
	}
	// main@1 was removed before the endpoint; the endpoint's tag is already out
	// of its manager (the manager deletes before it closes).
	if hasTag(box, "main@1") {
		t.Fatal("main@1 is still registered while the retire is on the endpoint")
	}

	if !lifecycleMu.TryLock() {
		t.Fatal("the retire holds lifecycleMu while it waits for a slow close")
	}
	lifecycleMu.Unlock()

	// The next swap goes through while generation 1 is still closing.
	swapToGeneration(t, 3, 2)
	if got := slotOf(t, box, "proxy").Now(); got != "main@3" {
		t.Fatalf("the slot points at %q, want main@3", got)
	}
	if !retirePending(1) {
		t.Fatal("the retire of generation 1 is not pending while its close is blocked")
	}

	releaseSlowCloses()
	waitUntilRetireDone(t, 1)
	waitUntilGone(t, box, "main@2")
	if !hasTag(box, "main@3") || !hasTag(box, "proxy") {
		t.Fatal("the retires took the live generation or the slot with them")
	}
}

// Stop must wait for a remove that is in flight rather than close the managers
// underneath it, and must come back once that remove is done.
func TestStopWaitsForAnInFlightRetire(t *testing.T) {
	box := startSlowTestBox(t, slowTestConfig)

	swapToGeneration(t, 2, 1)
	waitForSlowClose(t)

	stopped := make(chan *gen.ErrorResp, 1)
	go func() {
		resp, _ := globalServer.Stop(context.Background(), &gen.EmptyReq{})
		stopped <- resp
	}()
	select {
	case <-stopped:
		t.Fatal("Stop returned while a retire was still closing an endpoint")
	case <-time.After(300 * time.Millisecond):
	}
	if currentBox() != box {
		t.Fatal("Stop unpublished the instance before the retire was done with it")
	}

	releaseSlowCloses()
	select {
	case resp := <-stopped:
		if resp.GetError() != "" {
			t.Fatal("Stop failed:", resp.GetError())
		}
	case <-time.After(10 * time.Second):
		t.Fatal("Stop did not return after the slow close was released")
	}
	if currentBox() != nil {
		t.Fatal("Stop left an instance published")
	}
	if got := liveGeneration(); got != 0 {
		t.Fatalf("Stop left the live generation at %d", got)
	}
}

// Past its budget a retire starts no further removes and leaves the rest to the
// sweeper — but the remove it is in finishes; nothing is abandoned on a timer.
func TestRetireBudgetLeavesTheRestToTheSweeper(t *testing.T) {
	previous := retireBudget
	retireBudget = 200 * time.Millisecond
	t.Cleanup(func() { retireBudget = previous })

	box := startSlowTestBox(t, `{
	  "log": {"level": "error"},
	  "endpoints": [
	    {"type": "slow-close", "tag": "slow-a@1"},
	    {"type": "slow-close", "tag": "slow-b@1"}
	  ],
	  "outbounds": [
	    {"type": "direct", "tag": "main@1"},
	    {"type": "phantom-slot", "tag": "proxy", "target": "main@1"}
	  ]
	}`)

	swapToGeneration(t, 2, 1)
	// Reverse creation order: main@1, then slow-b@1, then slow-a@1.
	if got := waitForSlowClose(t); got != "slow-b@1" {
		t.Fatalf("the first slow close is %q, want slow-b@1", got)
	}
	// Let the budget run out while the close is blocked, then let it finish.
	time.Sleep(2 * retireBudget)
	releaseSlowCloses()
	waitUntilRetireDone(t, 1)

	if !hasTag(box, "slow-a@1") {
		t.Fatal("the retire went on past its budget")
	}
	if hasTag(box, "slow-b@1") {
		t.Fatal("the close the retire was in did not complete")
	}

	sweepOrphanGenerations()
	if hasTag(box, "slow-a@1") {
		t.Fatal("the sweeper did not finish the retire")
	}
	if !hasTag(box, "main@2") {
		t.Fatal("the sweeper took the live generation")
	}
}
