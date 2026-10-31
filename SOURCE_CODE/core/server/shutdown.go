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
// Everything below exists so that every exit *after the core starts running*
// runs the same teardown.
//
// That qualifier is not weasel words (rev/1_V6.md L-1; the argument was
// sharpened by agent-3 in rev/4_V6.md §2). Three packages still exit by
// themselves, and they are not all the same case:
//
//   * parentcheck/ - CheckParentProcess runs before anything is installed, so
//     there is no DNS hook, no extra process and no Xray generation to undo.
//   * ipc/ - likewise, the dial loop finishes before the socket is handed to
//     runDispatch. (Since V2-118 it returns errors instead of exiting anyway.)
//   * boxmain/cmd_run.go:26 - a cobra subcommand of the CLI product. The GUI
//     core only calls boxmain.Create/Check/DisableColor, so the product never
//     reaches it.
//   * boxmain/cmd_run.go:136 (closeMonitor) is the one that is *not* clean:
//     Create() is reachable from server.go:390/506, and if instance.Start()
//     fails to return within FatalStopTimeout after a signal, the box may be
//     half-open (TUN or DNS already installed). The justification there is not
//     "nothing to clean" but "cleaning is exactly what is wedged": the teardown
//     goes through the same box. emergencyExit would still be better - it has a
//     deadline and would at least try - so this one is carded as V2-119 rather
//     than waved through.
//
// Widening the claim to cover them would mean either moving the teardown before
// the resources exist (a no-op dressed as safety) or rewriting the packages to
// take a callback they do not need.

import (
	"log"
	"os"
	"os/signal"
	"sync"
	"syscall"
	"time"
)

const (
	// A teardown that cannot finish in this long is abandoned: leaving the
	// machine dirty is bad, hanging the exit forever is worse (the GUI waits
	// for the process it just closed).
	emergencyTeardownTimeout = 5 * time.Second

	// Exit codes. The GUI logs a non-zero code as an error and zero as a normal
	// stop (Process.cpp:60), so "we could not start" must not be 0: that would
	// report a failed launch as a clean shutdown, the same class of bug as a
	// guard that reports success after refusing.
	exitCodeStartup  = 1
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
	//
	// Invariant that makes the cancel a fence rather than a sieve, written down
	// after rev/1_REVIEW_V4.md R-1 asked what can slip through between the two
	// calls below (it cannot, and the answer belongs here, not in a changelog):
	//   * scheduleRetire has exactly one call site, inside SwapOutbounds under
	//     lifecycleMu (server_swap.go:541 at :461) — and we hold lifecycleMu;
	//   * a goroutine that already made it past the drain re-checks ctx.Err()
	//     and currentBox() under retireMu (server_swap.go:786-788), while the
	//     instance is already detached (server.go:606), so it finds nothing.
	cancelPendingRetires()
	retireMu.Lock()
	defer retireMu.Unlock()

	teardownAllLocked()
}

// installSignalTeardown makes a polite kill run the teardown too.
//
// Until now "every exit" meant every exit the core chose. SIGTERM and SIGINT
// were nobody's: the runtime's default action kills the process without
// unwinding, so a `kill` from a service manager, a supervising GUI that
// escalates from TerminateProcess, or a user at a terminal left the machine as
// dirty as the old log.Fatal paths did.
//
// Windows TerminateProcess cannot be caught at all, which is why the parent
// watcher and Pdeathsig stay: signals are the third net, not a replacement.
func installSignalTeardown() {
	ch := make(chan os.Signal, 1)
	signal.Notify(ch, os.Interrupt, syscall.SIGTERM)
	go func() {
		sig := <-ch
		// Code 0: whoever sent the signal asked us to stop. Qt reports a
		// process killed by a signal as CrashExit anyway, so reporting a
		// controlled stop as a crash would be the wrong way round.
		emergencyExit(0, "terminated by %v", sig)
	}()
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
