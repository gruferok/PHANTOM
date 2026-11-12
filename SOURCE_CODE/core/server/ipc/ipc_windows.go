//go:build windows

package ipc

import (
	"fmt"
	"net"
	"time"

	"github.com/tailscale/go-winio"
	"golang.org/x/sys/windows"
)

func ConnectIPC(socketName string, expectedPid int) (net.Conn, error) {
	timeout := 5 * time.Second
	conn, err := winio.DialPipe(socketName, &timeout)
	if err != nil {
		return nil, err
	}

	// See ipc_unix.go: return, never exit. The caller owns the retry policy,
	// and the exit code that used to come out of log.Fatalf matched
	// exitCodeStartup only by coincidence.
	fail := func(err error) (net.Conn, error) {
		conn.Close()
		return nil, err
	}

	type fdConn interface{ Fd() uintptr }
	fc, ok := conn.(fdConn)
	if !ok {
		return fail(fmt.Errorf("ipc: pipe connection does not expose Fd() (type %T)", conn))
	}

	var serverPid uint32
	if err := windows.GetNamedPipeServerProcessId(windows.Handle(fc.Fd()), &serverPid); err != nil {
		return fail(fmt.Errorf("ipc: GetNamedPipeServerProcessId: %w", err))
	}
	if int(serverPid) != expectedPid {
		return fail(&PeerMismatchError{Peer: int(serverPid), Expected: expectedPid})
	}
	return conn, nil
}
