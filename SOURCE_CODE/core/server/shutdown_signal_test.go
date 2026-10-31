//go:build !windows

package main

// os.Process.Signal only supports Kill on Windows, so signalling a child with
// SIGTERM there fails with "not supported by windows" long before the code
// under test runs (rev/2_REVIEW_final_ack.md N2). The handler itself is
// portable; this test is not, so it lives behind its own constraint instead of
// taking the other five tests down with it.

import (
	"fmt"
	"os"
	"os/exec"
	"strings"
	"syscall"
	"testing"
	"time"
)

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
