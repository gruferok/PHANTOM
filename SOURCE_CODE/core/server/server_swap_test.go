// v2: hot swap — tests for SwapOutbounds against a real running instance.
//
// The instance is built from a config with no inbounds, and the outbounds are
// `direct` or a `socks` pointing at a port nobody listens on, so nothing listens
// and nothing dials: the tests assert on the shape of the running instance (which
// tags exist, where the slot points) rather than on traffic. The slot's own dialing
// behaviour is covered by internal/slot. `socks` rather than `direct` wherever a
// chain is needed, because this fork refuses `detour` on a direct outbound.
package main

import (
	"ThroneCore/gen"
	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/boxmain"
	"ThroneCore/internal/slot"
	"context"
	"log"
	"testing"
	"time"
)

// A one-link chain at generation 1 behind the stable `proxy` slot, the smallest
// thing the generator can emit.
const swapTestConfig = `{
  "log": {"level": "error"},
  "outbounds": [
    {"type": "direct", "tag": "main@1"},
    {"type": "phantom-slot", "tag": "proxy", "target": "main@1"}
  ]
}`

func startSwapTestBox(t *testing.T, config string) *boxbox.Box {
	t.Helper()
	box, cancel, err := boxmain.Create([]byte(config))
	if err != nil {
		t.Fatal("create instance:", err)
	}
	publishTestBox(t, box, cancel)
	return box
}

// publishTestBox makes a box the running instance and tears it down the way Stop
// does: pending retires cancelled, then retireMu held across the close so a retire
// that is mid-remove finishes before the managers are closed.
func publishTestBox(t *testing.T, box *boxbox.Box, cancel context.CancelFunc) {
	t.Helper()
	setBoxInstance(box, cancel)
	adoptStartGeneration(box)
	t.Cleanup(func() {
		cancelPendingRetires()
		retireMu.Lock()
		defer retireMu.Unlock()
		setBoxInstance(nil, nil)
		box.CloseWithTimeout(cancel, 2*time.Second, log.Println, false)
		resetSwapState()
	})
}

func slotOf(t *testing.T, box *boxbox.Box, tag string) *slot.Slot {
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

func hasTag(box *boxbox.Box, tag string) bool {
	_, loaded := box.Outbound().Outbound(tag)
	return loaded
}

func waitUntilGone(t *testing.T, box *boxbox.Box, tag string) {
	t.Helper()
	deadline := time.Now().Add(20 * time.Second)
	for time.Now().Before(deadline) {
		if !hasTag(box, tag) {
			return
		}
		time.Sleep(50 * time.Millisecond)
	}
	t.Fatalf("%s was still there after the retire window", tag)
}

func swap(t *testing.T, in *gen.SwapOutboundsReq) *gen.SwapOutboundsResp {
	t.Helper()
	resp, err := globalServer.SwapOutbounds(context.Background(), in)
	if err != nil {
		t.Fatal("SwapOutbounds returned a transport error:", err)
	}
	return resp
}

// The whole path: a new generation is created, the slot moves onto it, and the old
// generation is retired.
func TestSwapOutboundsAppliesAndRetires(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)
	proxy := slotOf(t, box, "proxy")

	if got := liveGeneration(); got != 1 {
		t.Fatalf("the instance started at generation %d, want 1", got)
	}

	resp := swap(t, &gen.SwapOutboundsReq{
		Generation: To(int32(2)),
		// Nearest to the PC first, exit last.
		Outbounds: []string{
			`{"type":"socks","tag":"main-1@2","server":"127.0.0.1","server_port":1080}`,
			`{"type":"socks","tag":"main@2","server":"127.0.0.1","server_port":1080,"detour":"main-1@2"}`,
		},
		SlotTargets:       []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@2")}},
		InterruptExisting: To(true),
		RetireGeneration:  To(int32(1)),
	})
	if resp.GetError() != "" {
		t.Fatal("swap to generation 2 failed:", resp.GetError())
	}
	if resp.GetAppliedMs() < 0 {
		t.Fatalf("applied_ms = %d", resp.GetAppliedMs())
	}
	if got := proxy.Now(); got != "main@2" {
		t.Fatalf("the slot points at %q, want main@2", got)
	}
	if got := liveGeneration(); got != 2 {
		t.Fatalf("live generation is %d, want 2", got)
	}
	if !hasTag(box, "main@2") || !hasTag(box, "main-1@2") {
		t.Fatal("generation 2 is not fully there")
	}

	// The retire runs off the RPC's thread.
	waitUntilGone(t, box, "main@1")
	if !hasTag(box, "main@2") {
		t.Fatal("retiring generation 1 took generation 2 with it")
	}
	if !hasTag(box, "proxy") {
		t.Fatal("retiring generation 1 removed the slot")
	}
}

// A refused swap must leave the running instance exactly as it was: this is what
// keeps the tunnel up when a new server turns out to be unusable.
func TestSwapOutboundsRejectsBadRequests(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)
	proxy := slotOf(t, box, "proxy")

	cases := map[string]*gen.SwapOutboundsReq{
		"not a newer generation": {
			Generation:  To(int32(1)),
			Outbounds:   []string{`{"type":"direct","tag":"main@1x"}`},
			SlotTargets: []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@1x")}},
		},
		"malformed outbound JSON": {
			Generation: To(int32(2)),
			Outbounds:  []string{`{"type":"direct","tag":`},
		},
		"unknown outbound type": {
			Generation: To(int32(2)),
			Outbounds:  []string{`{"type":"no-such-protocol","tag":"main@2"}`},
		},
		"tag without a generation": {
			Generation: To(int32(2)),
			Outbounds:  []string{`{"type":"direct","tag":"main"}`},
		},
		"tag of another generation": {
			Generation: To(int32(2)),
			Outbounds:  []string{`{"type":"direct","tag":"main@3"}`},
		},
		"tag already in use": {
			Generation: To(int32(2)),
			Outbounds:  []string{`{"type":"direct","tag":"main@1"}`},
		},
		"slot that does not exist": {
			Generation:  To(int32(2)),
			Outbounds:   []string{`{"type":"direct","tag":"main@2"}`},
			SlotTargets: []*gen.SlotTarget{{Slot: To("no-slot"), Target: To("main@2")}},
		},
		"slot that is not a slot": {
			Generation:  To(int32(2)),
			Outbounds:   []string{`{"type":"direct","tag":"main@2"}`},
			SlotTargets: []*gen.SlotTarget{{Slot: To("main@1"), Target: To("main@2")}},
		},
		"incomplete slot target": {
			Generation:  To(int32(2)),
			Outbounds:   []string{`{"type":"direct","tag":"main@2"}`},
			SlotTargets: []*gen.SlotTarget{{Slot: To("proxy")}},
		},
		// The generation being kept is exactly the one a retire would take out
		// from under the slot.
		"slot target in the generation being retired": {
			Generation:       To(int32(2)),
			Outbounds:        []string{`{"type":"direct","tag":"main@2"}`},
			SlotTargets:      []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@1")}},
			RetireGeneration: To(int32(1)),
		},
		"slot target that does not exist": {
			Generation:  To(int32(2)),
			Outbounds:   []string{`{"type":"direct","tag":"main@2"}`},
			SlotTargets: []*gen.SlotTarget{{Slot: To("proxy"), Target: To("nowhere")}},
		},
	}

	for name, req := range cases {
		resp := swap(t, req)
		if resp.GetError() == "" {
			t.Fatalf("%s: the swap was accepted", name)
		}
		if got := proxy.Now(); got != "main@1" {
			t.Fatalf("%s: the slot moved to %q", name, got)
		}
		if got := liveGeneration(); got != 1 {
			t.Fatalf("%s: live generation became %d", name, got)
		}
		if !hasTag(box, "main@1") {
			t.Fatalf("%s: the running generation was removed", name)
		}
		if hasTag(box, "main@2") {
			t.Fatalf("%s: something of the refused generation was left behind", name)
		}
	}
}

// An outbound that parses but fails to create — here a socks outbound with a
// version the constructor rejects — is caught after the earlier outbounds of the
// request have been created, so this is the path where the part of the generation
// that already exists has to be unwound.
func TestSwapOutboundsRollsBackOnCreateFailure(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)
	proxy := slotOf(t, box, "proxy")

	resp := swap(t, &gen.SwapOutboundsReq{
		Generation: To(int32(2)),
		Outbounds: []string{
			`{"type":"direct","tag":"main-1@2"}`,
			`{"type":"socks","tag":"main@2","server":"127.0.0.1","server_port":1080,"version":"9"}`,
		},
		SlotTargets: []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@2")}},
	})
	if resp.GetError() == "" {
		t.Fatal("a swap with an outbound that cannot be created was accepted")
	}
	if got := proxy.Now(); got != "main@1" {
		t.Fatalf("the slot moved to %q", got)
	}
	if hasTag(box, "main-1@2") || hasTag(box, "main@2") {
		t.Fatal("the rolled-back generation is still registered")
	}
	if !hasTag(box, "main@1") {
		t.Fatal("the running generation was removed")
	}
	if got := liveGeneration(); got != 1 {
		t.Fatalf("live generation became %d", got)
	}
}

// A config without a phantom-slot has no generations, whatever its tags look
// like: a custom full config may well call its outbounds "x@1". Neither the
// sweeper nor a swap may treat such tags as ours.
func TestInstanceWithoutSlotsIsNotSwappable(t *testing.T) {
	box := startSwapTestBox(t, `{
	  "log": {"level": "error"},
	  "outbounds": [
	    {"type": "direct", "tag": "exit@1"},
	    {"type": "direct", "tag": "exit@2"}
	  ]
	}`)
	if got := liveGeneration(); got != 0 {
		t.Fatalf("an instance without slots adopted generation %d", got)
	}
	sweepOrphanGenerations()
	if !hasTag(box, "exit@1") || !hasTag(box, "exit@2") {
		t.Fatal("the sweeper retired the user's own outbounds")
	}
	resp := swap(t, &gen.SwapOutboundsReq{
		Generation: To(int32(3)),
		Outbounds:  []string{`{"type":"direct","tag":"exit@3"}`},
	})
	if resp.GetError() == "" {
		t.Fatal("a swap on an instance without slots was accepted")
	}
	if hasTag(box, "exit@3") {
		t.Fatal("the refused swap created something")
	}
}

// A generation nobody asked to retire is swept, because leaving it would leak its
// outbounds and their connections for the rest of the session.
func TestSweepRetiresOrphanGenerations(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)

	resp := swap(t, &gen.SwapOutboundsReq{
		Generation:  To(int32(2)),
		Outbounds:   []string{`{"type":"direct","tag":"main@2"}`},
		SlotTargets: []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@2")}},
		// No RetireGeneration: generation 1 is left behind on purpose.
	})
	if resp.GetError() != "" {
		t.Fatal("swap to generation 2 failed:", resp.GetError())
	}
	if !hasTag(box, "main@1") {
		t.Fatal("generation 1 went away without being asked to")
	}

	sweepOrphanGenerations()
	if hasTag(box, "main@1") {
		t.Fatal("the sweeper left the orphan generation in place")
	}
	if !hasTag(box, "main@2") {
		t.Fatal("the sweeper took the live generation")
	}
}

// The retire order removes a member before what it detours to, so dependency
// refusals do not leave part of a chain for the sweeper.
func TestRetireOrderPutsDependentsFirst(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)

	resp := swap(t, &gen.SwapOutboundsReq{
		Generation: To(int32(2)),
		Outbounds: []string{
			`{"type":"socks","tag":"main-2@2","server":"127.0.0.1","server_port":1080}`,
			`{"type":"socks","tag":"main-1@2","server":"127.0.0.1","server_port":1080,"detour":"main-2@2"}`,
			`{"type":"socks","tag":"main@2","server":"127.0.0.1","server_port":1080,"detour":"main-1@2"}`,
		},
		SlotTargets: []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@2")}},
	})
	if resp.GetError() != "" {
		t.Fatal("swap to generation 2 failed:", resp.GetError())
	}

	order := retireOrder(box, 2)
	got := make([]string, 0, len(order))
	for _, member := range order {
		got = append(got, member.tag)
	}
	want := []string{"main@2", "main-1@2", "main-2@2"}
	if len(got) != len(want) {
		t.Fatalf("retire order = %v, want %v", got, want)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Fatalf("retire order = %v, want %v", got, want)
		}
	}
}

func TestSwapRefusesToRetireWithSlotLeftBehind(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)

	resp := swap(t, &gen.SwapOutboundsReq{
		Generation:       To(int32(2)),
		Outbounds:        []string{`{"type":"direct","tag":"main@2"}`},
		RetireGeneration: To(int32(1)),
		// No SlotTargets: proxy would still point into the retired generation.
	})
	if resp.GetError() == "" {
		t.Fatal("a swap that retires the target under proxy was accepted")
	}
	if hasTag(box, "main@2") {
		t.Fatal("the refused swap created main@2")
	}
	if got := slotOf(t, box, "proxy").Now(); got != "main@1" {
		t.Fatalf("slot target = %q after the refused swap, want main@1", got)
	}
	if !hasTag(box, "main@1") || liveGeneration() != 1 {
		t.Fatal("the refused swap disturbed the live generation")
	}
}

func TestDependentOutboundRemoveIsNonDestructive(t *testing.T) {
	box := startSwapTestBox(t, swapTestConfig)
	resp := swap(t, &gen.SwapOutboundsReq{
		Generation: To(int32(2)),
		Outbounds: []string{
			`{"type":"socks","tag":"main-2@2","server":"127.0.0.1","server_port":1080}`,
			`{"type":"socks","tag":"main-1@2","server":"127.0.0.1","server_port":1080,"detour":"main-2@2"}`,
			`{"type":"socks","tag":"main@2","server":"127.0.0.1","server_port":1080,"detour":"main-1@2"}`,
		},
		SlotTargets: []*gen.SlotTarget{{Slot: To("proxy"), Target: To("main@2")}},
	})
	if resp.GetError() != "" {
		t.Fatal("create chain generation:", resp.GetError())
	}
	if err := slotOf(t, box, "proxy").Retarget("main@1", false); err != nil {
		t.Fatal("retarget proxy out of the test chain:", err)
	}

	if err := box.Outbound().Remove("main-2@2"); err == nil {
		t.Fatal("removing a depended-on chain hop was accepted")
	}
	if !hasTag(box, "main-2@2") {
		t.Fatal("a refused dependency removal discarded the outbound tag")
	}
	// Dependents first: every removal now succeeds and the refused hop remains
	// available when its turn comes.
	for _, tag := range []string{"main@2", "main-1@2", "main-2@2"} {
		if err := box.Outbound().Remove(tag); err != nil {
			t.Fatalf("remove %s in dependency order: %v", tag, err)
		}
	}
}

func TestGenerationOfTag(t *testing.T) {
	for tag, want := range map[string]int{
		"main@7":     7,
		"main-1@12":  12,
		"pool-3-0@2": 2,
		"route-0@1":  1,
		// Stable slots and everything a pre-generation build emits belong to no
		// generation, which is what keeps them out of every retire.
		"proxy":       0,
		"warp-bypass": 0,
		"main-tail":   0,
		"rslot-0":     0,
		"main@":       0,
		"main@0":      0,
		"main@x":      0,
		"main@-1":     0,
		"@":           0,
	} {
		got, ok := generationOfTag(tag)
		if want == 0 {
			if ok {
				t.Fatalf("generationOfTag(%q) = %d, want none", tag, got)
			}
			continue
		}
		if !ok || got != want {
			t.Fatalf("generationOfTag(%q) = %d, %v; want %d, true", tag, got, ok, want)
		}
	}
}
