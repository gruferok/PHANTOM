package xray

import (
	"runtime"
	"testing"
	"time"

	"github.com/xtls/xray-core/core"
)

// V2-104. sweep() used to read `active` and `lastUse` *before* taking g.mu, then take
// the instance under it. A connection arriving in that gap had already counted itself in
// (handle does active.Add(1) before ensure()) and been handed this very instance by
// ensure(), and sweep would then close it underneath the connection.
//
// The test makes the gap deterministic instead of hoping for a scheduling accident: it
// holds g.mu itself, so whoever arrives at the lock queues up behind it. The connection
// is counted in while sweep is queued. An implementation that only checks after acquiring
// the lock sees active>0 and declines; one that checked before the lock has already
// decided and takes the instance anyway.
func TestTakeIdleDoesNotRaceWithAnIncomingConnection(t *testing.T) {
	g := &Gate{idle: time.Millisecond, instance: &core.Instance{}}
	g.lastUse.Store(time.Now().Add(-time.Hour).UnixNano()) // long idle, ready to be swept

	g.mu.Lock() // the critical section sweep must share with ensure()
	taken := make(chan *core.Instance, 1)
	go func() { taken <- g.takeIdle() }()

	// Let the sweeper reach the lock. On the buggy shape it runs its two checks first
	// and queues up having already decided to take the instance.
	runtime.Gosched()
	time.Sleep(20 * time.Millisecond)

	g.active.Add(1) // a connection arrives, exactly as handle() does before ensure()
	g.mu.Unlock()

	select {
	case instance := <-taken:
		if instance != nil {
			t.Fatal("takeIdle handed out the instance while a connection was active: " +
				"that connection would have it closed underneath it")
		}
	case <-time.After(2 * time.Second):
		t.Fatal("takeIdle did not return")
	}
}

// Contract tests for the decision itself — these hold whichever way the lock is arranged,
// and they fail loudly if the fix over-corrects into never sweeping at all.
func TestTakeIdleTakesAnIdleInstance(t *testing.T) {
	g := &Gate{idle: time.Millisecond, instance: &core.Instance{}}
	g.lastUse.Store(time.Now().Add(-time.Hour).UnixNano())

	if got := g.takeIdle(); got == nil {
		t.Fatal("an idle gate with no connections must hand its instance out to be closed")
	}
	if g.instance != nil {
		t.Fatal("the instance must be cleared while it is handed out, or a second caller gets it too")
	}
	if again := g.takeIdle(); again != nil {
		t.Fatal("the same instance was handed out twice")
	}
}

func TestTakeIdleKeepsABusyInstance(t *testing.T) {
	g := &Gate{idle: time.Millisecond, instance: &core.Instance{}}
	g.lastUse.Store(time.Now().Add(-time.Hour).UnixNano())
	g.active.Add(1)

	if got := g.takeIdle(); got != nil {
		t.Fatal("a gate with a live connection must keep its instance")
	}
}

func TestTakeIdleRespectsTheIdleWindow(t *testing.T) {
	g := &Gate{idle: time.Hour, instance: &core.Instance{}}
	g.lastUse.Store(time.Now().UnixNano())

	if got := g.takeIdle(); got != nil {
		t.Fatal("the instance was taken before the idle window elapsed")
	}
}

func TestTakeIdleNeverSweepsWhenIdleIsZero(t *testing.T) {
	// idle == 0 means "keep the instance resident once started".
	g := &Gate{idle: 0, instance: &core.Instance{}}
	g.lastUse.Store(time.Now().Add(-24 * time.Hour).UnixNano())

	if got := g.takeIdle(); got != nil {
		t.Fatal("idle 0 means resident; the instance must never be swept")
	}
}

// There is deliberately no probabilistic stress test here. I wrote one, and it reported
// 70 "violations" that were its own measurement error: it read `active` *after* takeIdle
// had returned, but a connection may legitimately arrive in the microsecond after the
// instance was handed out — handle() then simply brings up a new one. Measuring the right
// invariant from outside requires observing the take and the counter in the same critical
// section, which is only possible from inside the package under test. The deterministic
// test above does exactly that by owning g.mu, so the counter cannot move unseen.
