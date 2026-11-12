//go:build linux || darwin

package ipc

import (
	"fmt"
	"net"
)

func ConnectIPC(socketName string, expectedPid int) (net.Conn, error) {
	conn, err := net.Dial("unix", socketName)
	if err != nil {
		return nil, err
	}

	// Every branch below closes the connection before returning: the caller
	// keeps the socket only when the peer is the parent it asked for.
	fail := func(err error) (net.Conn, error) {
		conn.Close()
		return nil, err
	}

	uc, ok := conn.(*net.UnixConn)
	if !ok {
		return fail(fmt.Errorf("ipc: dial returned %T, expected *net.UnixConn", conn))
	}
	rc, err := uc.SyscallConn()
	if err != nil {
		return fail(fmt.Errorf("ipc: SyscallConn: %w", err))
	}

	var peerPid int
	var sockErr error
	if cerr := rc.Control(func(fd uintptr) {
		peerPid, sockErr = getServerPid(int(fd))
	}); cerr != nil {
		return fail(fmt.Errorf("ipc: Control: %w", cerr))
	}
	if sockErr != nil {
		return fail(fmt.Errorf("ipc: get peer pid: %w", sockErr))
	}
	if peerPid != expectedPid {
		return fail(&PeerMismatchError{Peer: peerPid, Expected: expectedPid})
	}
	return conn, nil
}
