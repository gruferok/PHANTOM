// Tests for the shutdown path (V2-101).
//
// What can be checked without a TUN: that the shared teardown is callable from
// the emergency path at all, that it is idempotent, and that two exits racing
// each other (the GUI closing the socket while it also asks for a stop) do not
// deadlock. The parts that need a device — the DNS hook actually being undone,
// the TUN really going down — are out of reach here and are covered by reading
// the code plus the probes in rev/verify_v2.py.
package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"strings"
	"sync"
	"syscall"
	"testing"
	"time"
)

// The emergency exit runs whichever fatal path fired: a dropped socket, the
// parent dying, the watchdog. It has to complete when nothing is running.
func TestTeardownOnIdleCoreReturns(t *testing.T) {
	done := make(chan struct{})
	go func() {
		defer close(done)
		teardownAll()
	}()
	select {
	case <-done:
	case <-time.After(5 * time.Second):
		t.Fatal("teardownAll did not return on an idle core: an emergency exit would " +
			"burn its whole deadline before os.Exit")
	}
}

// Stop calls teardownAllLocked and an emergency exit calls teardownAll; if the
// machine is already clean the second call must not panic on a nil instance.
func TestTeardownIsIdempotent(t *testing.T) {
	teardownAll()
	teardownAll()
}

// Two fatal paths can fire at the same time: dispatch notices the socket is
// gone exactly while the parent watcher notices the parent is gone. teardownMu
// serialises them, and the lock order (teardownMu -> lifecycleMu -> retireMu,
// the order Stop uses) is what keeps them from interleaving badly.
//
// Honest scope: on an idle core this passes even without teardownMu, because
// there is nothing to tear down and the locks are held for microseconds. It
// catches a lock-order inversion and a leaked lock, not a slow race.
func TestConcurrentTeardownDoesNotDeadlock(t *testing.T) {
	var wg sync.WaitGroup
	for i := 0; i < 4; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			teardownAll()
		}()
	}

	done := make(chan struct{})
	go func() {
		defer close(done)
		wg.Wait()
	}()
	select {
	case <-done:
	case <-time.After(10 * time.Second):
		t.Fatal("concurrent teardown deadlocked")
	}

	// The locks must be free afterwards: a wedged teardown would block any later
	// Start() forever, which is worse than the dirty machine it was fixing.
	acquired := make(chan struct{})
	go func() {
		lifecycleMu.Lock()
		lifecycleMu.Unlock()
		retireMu.Lock()
		retireMu.Unlock()
		close(acquired)
	}()
	select {
	case <-acquired:
	case <-time.After(5 * time.Second):
		t.Fatal("lifecycleMu/retireMu left locked after teardown")
	}
}

// The Stop RPC still has to report a clean result after the teardown moved into
// teardownAllLocked — a refactor here would silently break "stop" in the GUI.
func TestStopOnIdleCoreSucceeds(t *testing.T) {
	out, err := (&server{}).Stop(t.Context(), nil)
	if err != nil {
		t.Fatalf("Stop returned an error on an idle core: %v", err)
	}
	if out == nil {
		t.Fatal("Stop returned a nil response")
	}
	if out.GetError() != "" {
		t.Fatalf("Stop reported an error on an idle core: %q", out.GetError())
	}
}

// The point of the whole file: a fatal path must not call os.Exit on its own.
// Substituting the hook and running the exit in a child process is the only way
// to observe it — emergencyExit never returns.
func TestEmergencyExitRunsTeardown(t *testing.T) {
	if os.Getenv("SHUTDOWN_TEST_CHILD") == "hook" {
		teardownOnExit = func() { fmt.Print("teardown-ran") }
		emergencyExit(7, "child exiting")
		return // unreachable
	}
	cmd := exec.Command(os.Args[0], "-test.run=TestEmergencyExitRunsTeardown")
	cmd.Env = append(os.Environ(), "SHUTDOWN_TEST_CHILD=hook")
	out, err := cmd.CombinedOutput()

	var exit *exec.ExitError
	if !errors.As(err, &exit) {
		t.Fatalf("child did not fail: err=%v out=%s", err, out)
	}
	if code := exit.ExitCode(); code != 7 {
		t.Fatalf("exit code = %d, want the one passed to emergencyExit (7)", code)
	}
	if !strings.Contains(string(out), "teardown-ran") {
		t.Fatalf("teardown did not run before the exit; output: %s", out)
	}
}

// A teardown that wedges must not keep a privileged process alive after its GUI
// is gone: the deadline is the escape hatch.
func TestEmergencyExitDoesNotHangOnAStuckTeardown(t *testing.T) {
	if os.Getenv("SHUTDOWN_TEST_CHILD") == "hang" {
		teardownOnExit = func() { select {} }
		emergencyExit(9, "child exiting despite a stuck teardown")
		return // unreachable
	}
	cmd := exec.Command(os.Args[0], "-test.run=TestEmergencyExitDoesNotHangOnAStuckTeardown")
	cmd.Env = append(os.Environ(), "SHUTDOWN_TEST_CHILD=hang")

	done := make(chan error, 1)
	go func() { done <- cmd.Run() }()
	select {
	case err := <-done:
		var exit *exec.ExitError
		if !errors.As(err, &exit) || exit.ExitCode() != 9 {
			t.Fatalf("child should exit 9 after the deadline, got err=%v", err)
		}
	case <-time.After(emergencyTeardownTimeout + 15*time.Second):
		_ = cmd.Process.Kill()
		t.Fatal("emergency exit hung on a stuck teardown instead of using its deadline")
	}
}

// Signals are the third net after the teardown and Pdeathsig: a service manager
// or a user running `kill` gets a clean machine too. Observed the same way as
// the exit itself — a child process, because the handler never returns.
func TestSignalRunsTeardown(t *testing.T) {
	if os.Getenv("SHUTDOWN_TEST_CHILD") == "signal" {
		teardownOnExit = func() { fmt.Print("teardown-ran") }
		installSignalTeardown()
		// The parent waits for this line instead of sleeping: once it is out,
		// the handler is guaranteed to be installed.
		fmt.Println("handler-installed")
		select {}
	}

	cmd := exec.Command(os.Args[0], "-test.run=TestSignalRunsTeardown")
	cmd.Env = append(os.Environ(), "SHUTDOWN_TEST_CHILD=signal")
	out, err := cmd.StdoutPipe()
	if err != nil {
		t.Fatalf("stdout pipe: %v", err)
	}
	if err := cmd.Start(); err != nil {
		t.Fatalf("start child: %v", err)
	}

	type result struct {
		output string
		err    error
	}
	installed := make(chan struct{})
	done := make(chan result, 1)
	go func() {
		var b strings.Builder
		buf := make([]byte, 128)
		once := false
		for {
			n, rerr := out.Read(buf)
			b.Write(buf[:n])
			if !once && strings.Contains(b.String(), "handler-installed") {
				once = true
				close(installed)
			}
			if rerr != nil {
				break
			}
		}
		done <- result{b.String(), cmd.Wait()}
	}()

	select {
	case <-installed:
	case r := <-done:
		t.Fatalf("child exited before installing the handler: %v, output %s", r.err, r.output)
	case <-time.After(20 * time.Second):
		_ = cmd.Process.Kill()
		t.Fatal("child never reported the handler as installed")
	}

	if err := cmd.Process.Signal(syscall.SIGTERM); err != nil {
		t.Fatalf("SIGTERM: %v", err)
	}

	select {
	case r := <-done:
		if !strings.Contains(r.output, "teardown-ran") {
			t.Fatalf("SIGTERM skipped the teardown; output: %s", r.output)
		}
		// A signal is somebody asking us to stop, not a crash.
		if r.err != nil {
			t.Fatalf("child should exit 0 after a signal, got %v (output: %s)", r.err, r.output)
		}
	case <-time.After(30 * time.Second):
		_ = cmd.Process.Kill()
		t.Fatal("child ignored SIGTERM")
	}
}
