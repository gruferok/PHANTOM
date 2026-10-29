//go:build linux

package process

import "syscall"

// parentDeathSignal ties the extra process to us at the kernel level.
//
// teardownAll stops the extra process on every exit we get to run, but not on
// the one we do not: SIGKILL, the OOM killer, or a panic outside a recover.
// Linux then re-parents the child to init and it keeps running with the user's
// privileges long after the GUI and the tunnel are gone — the exact orphan
// V2-101 is about. PR_SET_PDEATHSIG closes that hole for free.
//
// SIGTERM and not SIGKILL: the child is an arbitrary program, and the polite
// signal lets it run its own cleanup the same way Stop does.
func setParentDeathSignal(attr *syscall.SysProcAttr) {
	attr.Pdeathsig = syscall.SIGTERM
}
