//go:build linux || darwin

package ipc

import (
	"net"
	"os"
	"path/filepath"
	"testing"
)

// socketPair listens on a unix socket in a temp dir and returns its path with a
// goroutine that accepts exactly one connection. The peer of everything dialed
// here is this very test process.
func socketPair(t *testing.T) string {
	t.Helper()
	// Unix socket paths are limited to ~104 bytes on darwin, so t.TempDir()
	// (which embeds the test name) is the wrong shape here.
	dir, err := os.MkdirTemp("", "ipc")
	if err != nil {
		t.Fatalf("temp dir: %v", err)
	}
	t.Cleanup(func() { os.RemoveAll(dir) })

	path := filepath.Join(dir, "s")
	ln, err := net.Listen("unix", path)
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	t.Cleanup(func() { ln.Close() })
	go func() {
		for {
			conn, err := ln.Accept()
			if err != nil {
				return
			}
			conn.Close()
		}
	}()
	return path
}

// TestPeerMismatchIsAnErrorNotAnExit is the acceptance test for V2-118.
//
// Before the fix ConnectIPC answered a mismatched peer with log.Fatalf, so this
// test could not have failed the way a test is supposed to fail: the test binary
// itself would have exited with code 1 from inside the call, and the runner
// would have reported a crashed package rather than a failed assertion. The
// check is worth keeping for the exit-code reason too — log.Fatalf happens to
// be os.Exit(1) and exitCodeStartup is 1, so the wrongness was invisible until
// somebody renumbered the codes.
func TestPeerMismatchIsAnErrorNotAnExit(t *testing.T) {
	path := socketPair(t)

	conn, err := ConnectIPC(path, os.Getpid()+1)
	if conn != nil {
		conn.Close()
		t.Fatal("ConnectIPC returned a live connection to a process that is not the expected parent")
	}
	if err == nil {
		t.Fatal("ConnectIPC accepted a socket whose peer is not the expected pid")
	}
	if !IsPeerMismatch(err) {
		t.Fatalf("want a PeerMismatchError, got %T: %v", err, err)
	}
}

// The guard must not be so eager that it rejects the parent it was asked for:
// a false positive here would be a core that never connects.
func TestMatchingPeerIsAccepted(t *testing.T) {
	path := socketPair(t)

	conn, err := ConnectIPC(path, os.Getpid())
	if err != nil {
		t.Fatalf("ConnectIPC refused its own process as peer: %v", err)
	}
	if conn == nil {
		t.Fatal("nil connection and nil error")
	}
	conn.Close()
}

// A path with no listener must come back as a plain dial error, not a peer
// verdict, or main.go would stop retrying a GUI that simply is not up yet.
func TestNoListenerIsRetryable(t *testing.T) {
	path := socketPair(t)
	os.Remove(path) // dir cleanup still works

	conn, err := ConnectIPC(path, os.Getpid())
	if conn != nil {
		conn.Close()
		t.Fatal("connected to a socket that does not exist")
	}
	if err == nil {
		t.Fatal("no error for a missing socket")
	}
	if IsPeerMismatch(err) {
		t.Fatalf("a missing socket was reported as a peer mismatch: %v", err)
	}
}
