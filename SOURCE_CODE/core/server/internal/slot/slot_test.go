// v2: hot swap — tests for the phantom-slot outbound.
//
// These build a real sing-box instance (boxbox.New + Start) so the slot goes
// through the genuine lifecycle: created from JSON by the registry, resolved at
// StartStateStart, retargeted while the box runs, and — the point of the whole
// design — the outbound it used to point at can still be removed from the running
// manager afterwards.
//
// The two targets are a test-only "probe" outbound rather than two `direct`
// outbounds, because two directs are indistinguishable from outside: the
// destination is chosen by the caller, so nothing in the returned connection says
// which outbound dialed it. A probe records the dial under its own mark and then
// hands back a real loopback connection, which is what the interrupt assertions
// need. Nothing here touches the network beyond 127.0.0.1.
package slot_test

import (
	"context"
	"errors"
	"net"
	"os"
	"sync"
	"testing"
	"time"

	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/slot"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/adapter/outbound"
	"github.com/sagernet/sing-box/common/interrupt"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/common/json"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"
)

// ---- the probe outbound ----

type probeOptions struct {
	Mark string `json:"mark"`
}

// Package-level because the outbound is built by the registry from JSON, which
// leaves no way to hand it a per-test listener address. Tests in this file run
// sequentially (none calls t.Parallel).
var probeState = struct {
	sync.Mutex
	dialTo string
	dials  map[string]int
}{dials: make(map[string]int)}

func resetProbes(dialTo string) {
	probeState.Lock()
	defer probeState.Unlock()
	probeState.dialTo = dialTo
	probeState.dials = make(map[string]int)
}

func probeDials(mark string) int {
	probeState.Lock()
	defer probeState.Unlock()
	return probeState.dials[mark]
}

type probe struct {
	outbound.Adapter
	mark string
}

func registerProbe(registry *outbound.Registry) {
	outbound.Register[probeOptions](registry, "probe",
		func(ctx context.Context, router adapter.Router, logger log.ContextLogger, tag string, options probeOptions) (adapter.Outbound, error) {
			return &probe{
				Adapter: outbound.NewAdapter("probe", tag, []string{N.NetworkTCP, N.NetworkUDP}, nil),
				mark:    options.Mark,
			}, nil
		})
}

func (p *probe) DialContext(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	probeState.Lock()
	target := probeState.dialTo
	probeState.dials[p.mark]++
	probeState.Unlock()
	return net.Dial("tcp", target)
}

func (p *probe) ListenPacket(ctx context.Context, destination M.Socksaddr) (net.PacketConn, error) {
	return nil, os.ErrInvalid
}

// ---- harness ----

// startMarkListener accepts on loopback and writes exactly one byte to every
// connection, which is how a test proves a connection is still alive.
func startMarkListener(t *testing.T) string {
	t.Helper()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal("listen:", err)
	}
	var mu sync.Mutex
	var accepted []net.Conn
	go func() {
		for {
			conn, acceptErr := listener.Accept()
			if acceptErr != nil {
				return
			}
			_, _ = conn.Write([]byte{1})
			mu.Lock()
			accepted = append(accepted, conn)
			mu.Unlock()
		}
	}()
	t.Cleanup(func() {
		_ = listener.Close()
		mu.Lock()
		for _, conn := range accepted {
			_ = conn.Close()
		}
		mu.Unlock()
	})
	return listener.Addr().String()
}

func newTestBox(t *testing.T, config string) *boxbox.Box {
	t.Helper()
	registry := include.OutboundRegistry()
	slot.Register(registry)
	registerProbe(registry)
	ctx := boxbox.Context(context.Background(), include.InboundRegistry(), registry,
		include.EndpointRegistry(), include.DNSTransportRegistry(), include.ServiceRegistry(),
		include.CertificateProviderRegistry())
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
	t.Cleanup(func() {
		_ = box.Close()
		cancel()
	})
	if err = box.Start(); err != nil {
		t.Fatal("start box:", err)
	}
	return box
}

const twoProbeConfig = `{
  "log": {"level": "error"},
  "outbounds": [
    {"type": "probe", "tag": "probe-a", "mark": "a"},
    {"type": "probe", "tag": "probe-b", "mark": "b"},
    {"type": "phantom-slot", "tag": "proxy", "target": "probe-a"}
  ]
}`

func mustSlot(t *testing.T, box *boxbox.Box, tag string) *slot.Slot {
	t.Helper()
	found, loaded := box.Outbound().Outbound(tag)
	if !loaded {
		t.Fatalf("outbound %s not found", tag)
	}
	asSlot, isSlot := found.(*slot.Slot)
	if !isSlot {
		t.Fatalf("outbound %s is a %T, not a slot", tag, found)
	}
	return asSlot
}

// externalContext marks the dial as a user connection, the way the router does for
// everything arriving from an inbound. Only these survive Interrupt(false).
func externalContext() context.Context {
	return interrupt.ContextWithIsExternalConnection(context.Background())
}

func dialThrough(t *testing.T, dialer N.Dialer, ctx context.Context) net.Conn {
	t.Helper()
	conn, err := dialer.DialContext(ctx, N.NetworkTCP, M.ParseSocksaddr("probe.invalid:80"))
	if err != nil {
		t.Fatal("dial through the slot:", err)
	}
	t.Cleanup(func() { _ = conn.Close() })
	return conn
}

// assertAlive consumes the single byte the listener wrote. Call it at most once
// per connection.
func assertAlive(t *testing.T, conn net.Conn, name string) {
	t.Helper()
	_ = conn.SetReadDeadline(time.Now().Add(3 * time.Second))
	var buf [1]byte
	n, err := conn.Read(buf[:])
	if err != nil || n != 1 {
		t.Fatalf("%s should still be open, read returned (%d, %v)", name, n, err)
	}
}

func assertClosed(t *testing.T, conn net.Conn, name string) {
	t.Helper()
	_ = conn.SetReadDeadline(time.Now().Add(3 * time.Second))
	var buf [1]byte
	_, err := conn.Read(buf[:])
	if err == nil {
		t.Fatalf("%s should have been interrupted, read succeeded", name)
	}
	var netErr net.Error
	if errors.As(err, &netErr) && netErr.Timeout() {
		t.Fatalf("%s should have been interrupted, read timed out instead", name)
	}
}

// ---- tests ----

// A slot resolves its target at start, moves new connections onto a new
// target, and leaves external connections of the old one alone until asked.
func TestSlotRetargetMovesNewConnections(t *testing.T) {
	resetProbes(startMarkListener(t))
	box := newTestBox(t, twoProbeConfig)
	proxy := mustSlot(t, box, "proxy")

	if got := proxy.Now(); got != "probe-a" {
		t.Fatalf("Now() = %q, want probe-a", got)
	}
	if got := proxy.All(); len(got) != 1 || got[0] != "probe-a" {
		t.Fatalf("All() = %v, want [probe-a]", got)
	}

	external1 := dialThrough(t, proxy, externalContext())
	internal1 := dialThrough(t, proxy, context.Background())
	if probeDials("a") != 2 {
		t.Fatalf("probe-a took %d dials, want 2", probeDials("a"))
	}

	if err := proxy.Retarget("probe-b", false); err != nil {
		t.Fatal("retarget to probe-b:", err)
	}
	if got := proxy.Now(); got != "probe-b" {
		t.Fatalf("after retarget Now() = %q, want probe-b", got)
	}

	external2 := dialThrough(t, proxy, externalContext())
	if probeDials("b") != 1 {
		t.Fatalf("probe-b took %d dials, want 1", probeDials("b"))
	}
	if probeDials("a") != 2 {
		t.Fatalf("probe-a took %d dials after the retarget, want 2", probeDials("a"))
	}

	// interrupt=false closes the slot's internal connections (DNS, probes) and
	// spares the user's.
	assertClosed(t, internal1, "the internal connection through probe-a")
	assertAlive(t, external1, "the external connection through probe-a")
	assertAlive(t, external2, "the external connection through probe-b")

	if err := proxy.Retarget("probe-a", true); err != nil {
		t.Fatal("retarget back to probe-a:", err)
	}
	assertClosed(t, external1, "the external connection through probe-a")
	assertClosed(t, external2, "the external connection through probe-b")
}

// The generation mechanics: an outbound created on the running manager is a valid
// target, and the outbound the slot used to point at can then be removed —
// which is only true because the slot declares no dependencies.
func TestSlotRetargetToOutboundCreatedWhileRunning(t *testing.T) {
	resetProbes(startMarkListener(t))
	box := newTestBox(t, twoProbeConfig)
	proxy := mustSlot(t, box, "proxy")

	err := box.Outbound().Create(context.Background(), box.Router(),
		box.LogFactory().NewLogger("outbound/probe[probe-c]"), "probe-c", "probe",
		&probeOptions{Mark: "c"})
	if err != nil {
		t.Fatal("create probe-c on the running manager:", err)
	}

	if err = proxy.Retarget("probe-c", true); err != nil {
		t.Fatal("retarget to probe-c:", err)
	}
	dialThrough(t, proxy, externalContext())
	if probeDials("c") != 1 {
		t.Fatalf("probe-c took %d dials, want 1", probeDials("c"))
	}

	// The retired generation goes away even though the slot pointed at it a
	// moment ago; with Dependencies() non-empty this would fail with
	// "outbound[probe-a] is depended by proxy".
	if err = box.Outbound().Remove("probe-a"); err != nil {
		t.Fatal("remove probe-a after retargeting away from it:", err)
	}
	if _, loaded := box.Outbound().Outbound("probe-a"); loaded {
		t.Fatal("probe-a is still registered after Remove")
	}
}

// A failed retarget must leave the slot where it was, so a swap that cannot be
// applied does not take the tunnel down with it.
func TestSlotRetargetRejectsBadTarget(t *testing.T) {
	resetProbes(startMarkListener(t))
	box := newTestBox(t, twoProbeConfig)
	proxy := mustSlot(t, box, "proxy")

	for _, target := range []string{"", "probe-missing", "proxy"} {
		if err := proxy.Retarget(target, false); err == nil {
			t.Fatalf("Retarget(%q) should have failed", target)
		}
		if got := proxy.Now(); got != "probe-a" {
			t.Fatalf("after a failed Retarget(%q) Now() = %q, want probe-a", target, got)
		}
	}

	dialThrough(t, proxy, externalContext())
	if probeDials("a") != 1 {
		t.Fatalf("probe-a took %d dials, want 1", probeDials("a"))
	}
}

// A slot whose target does not exist must fail the whole instance at start rather
// than come up as a black hole.
func TestSlotMissingTargetFailsStart(t *testing.T) {
	resetProbes(startMarkListener(t))
	registry := include.OutboundRegistry()
	slot.Register(registry)
	registerProbe(registry)
	ctx := boxbox.Context(context.Background(), include.InboundRegistry(), registry,
		include.EndpointRegistry(), include.DNSTransportRegistry(), include.ServiceRegistry(),
		include.CertificateProviderRegistry())

	for name, config := range map[string]string{
		"unknown target": `{"log":{"level":"error"},"outbounds":[{"type":"phantom-slot","tag":"proxy","target":"nowhere"}]}`,
		"no target":      `{"log":{"level":"error"},"outbounds":[{"type":"phantom-slot","tag":"proxy"}]}`,
		"self target":    `{"log":{"level":"error"},"outbounds":[{"type":"phantom-slot","tag":"proxy","target":"proxy"}]}`,
	} {
		options, err := json.UnmarshalExtendedContext[option.Options](ctx, []byte(config))
		if err != nil {
			// A bad target is caught at parse time only if the JSON itself is
			// wrong; these configs are well-formed, so this is a real failure.
			t.Fatalf("%s: parse config: %v", name, err)
		}
		boxCtx, cancel := context.WithCancel(ctx)
		box, err := boxbox.New(boxbox.Options{Context: boxCtx, Options: options})
		if err == nil {
			err = box.Start()
			_ = box.Close()
		}
		cancel()
		if err == nil {
			t.Fatalf("%s: the instance started with an unusable slot", name)
		}
	}
}
