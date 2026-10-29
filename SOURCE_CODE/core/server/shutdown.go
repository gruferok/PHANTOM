package main

// Graceful shutdown for the paths that are not the Stop RPC.
//
// A TUN run leaves things on the machine that only the core can undo: the
// system DNS points at an interface that dies with us (macOS keeps that
// setting until the next start), the extra process keeps running with the
// user's privileges, and the Xray generations keep their listeners. The Stop
// RPC unwinds all of it; a dropped IPC connection, a watchdog kill or the
// parent exiting used to call log.Fatal straight from that moment, so none of
// it happened and the machine stayed dirty until the next launch.
//
// Everything below exists so that *every* exit runs the same teardown.

import (
	"log"
	"os"
	"sync"
	"time"
)

const (
	// A teardown that cannot finish in this long is abandoned: leaving the
	// machine dirty is bad, hanging the exit forever is worse (the GUI waits
	// for the process it just closed).
	emergencyTeardownTimeout = 5 * time.Second

	// Exit codes. The GUI only knows "0 = clean, non-zero = crashed", so the
	// panics keep 2 and the watchdog kill is not a panic of ours.
	exitCodePanic    = 2
	exitCodeWatchdog = 3
)

// teardownMu guards against two teardownAll calls running at once; the RPC
// path and an emergency exit can overlap when the GUI closes the socket while
// it is also asking us to stop.
var teardownMu sync.Mutex

// teardownOnExit is what emergencyExit runs before leaving. A variable, not a
// direct call, so a test can substitute a hook and prove the exit really goes
// through the teardown instead of os.Exit straight from the fatal path.
var teardownOnExit = teardownAll

// teardownAll is the unwind that Stop performs, callable from any goroutine.
// It takes the locks Stop takes, in the same order, and is safe to call twice.
func teardownAll() {
	teardownMu.Lock()
	defer teardownMu.Unlock()

	lifecycleMu.Lock()
	defer lifecycleMu.Unlock()
	// Same order as Stop: cancel pending retires first, then take retireMu so a
	// retire that already holds it finishes its remove loop before we tear down.
	cancelPendingRetires()
	retireMu.Lock()
	defer retireMu.Unlock()

	teardownAllLocked()
}

// emergencyExit is the only exit that still cleans up: it runs teardownAll with
// a deadline and then leaves with the given code. Calling it blocks, so it is
// the last thing a goroutine does.
func emergencyExit(code int, format string, args ...any) {
	log.Printf(format, args...)

	done := make(chan struct{})
	go func() {
		defer close(done)
		defer func() {
			// A panic inside the teardown must not swallow the exit.
			if r := recover(); r != nil {
				log.Printf("emergency shutdown panicked: %v", r)
			}
		}()
		teardownOnExit()
	}()

	select {
	case <-done:
		log.Println("emergency shutdown: machine left clean")
	case <-time.After(emergencyTeardownTimeout):
		// Still exit: a wedged teardown (a stuck RPC inside box.Close, say) must
		// not keep a privileged process alive after its GUI is gone.
		log.Printf("emergency shutdown: teardown did not finish in %s, exiting anyway", emergencyTeardownTimeout)
	}
	os.Exit(code)
}
