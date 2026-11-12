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
//
// Known narrowness, raised independently by agents 1 and 3 (rev/1_REVIEW_V5.md,
// rev/3_REVIEW_V4.md): PR_SET_PDEATHSIG belongs to the *thread* that forked, and
// Go schedules the goroutine that calls startCmd on whichever M the runtime
// likes. Today that M lives as long as the process, so the signal arrives when
// the core dies — which is the case this exists for. If a future change pins,
// parks or unpins that M, the guarantee becomes a race. runtime.LockOSThread is
// the fix, but locking and then letting the goroutine exit would tear the
// thread down and kill the child early, so it needs a resident goroutine and a
// Windows Job Object in the same change — tracked as the same residual, not
// bolted on here untested.
func setParentDeathSignal(attr *syscall.SysProcAttr) {
	attr.Pdeathsig = syscall.SIGTERM
}
