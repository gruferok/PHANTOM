package ipc

import (
	"errors"
	"fmt"
)

// PeerMismatchError is the one failure inside ConnectIPC that is a verdict, not
// an accident: the socket we dialed belongs to a process other than the parent
// we expected. Retrying cannot fix that, and a caller that retries anyway is
// asking the impostor again.
//
// It used to be log.Fatalf, which exited the process from inside a library and
// made the caller's retry loop unreachable for this branch. The exit code
// happened to come out right — log.Fatalf is os.Exit(1) and main.go's
// exitCodeStartup is 1 — but by coincidence, not by construction, so the next
// person to renumber the codes would have changed the answer silently
// (rev/1_V6.md, Verity's addition to L-1).
type PeerMismatchError struct {
	Peer     int
	Expected int
}

func (e *PeerMismatchError) Error() string {
	return fmt.Sprintf("socket peer pid %d does not match expected parent pid %d", e.Peer, e.Expected)
}

// IsPeerMismatch reports whether err came from the peer check. A helper so the
// caller does not have to import errors just for this.
func IsPeerMismatch(err error) bool {
	var target *PeerMismatchError
	return errors.As(err, &target)
}
