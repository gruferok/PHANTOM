//go:build unix && !linux

package process

import "syscall"

// No PR_SET_PDEATHSIG outside Linux, so this half of V2-101 stays open on
// darwin/freebsd; the teardown in shutdown.go is what covers them. macOS has
// kqueue EVFILT_PROC and FreeBSD has PROC_REAP_ACQUIRE, but neither is worth a
// dependency until someone runs the Core there — see rev/4_V6.md.
func setParentDeathSignal(attr *syscall.SysProcAttr) {}
