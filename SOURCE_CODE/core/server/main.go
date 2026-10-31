package main

import (
	"ThroneCore/internal/boxmain"
	"ThroneCore/ipc"
	"ThroneCore/parentcheck"
	"fmt"
	"github.com/xtls/xray-core/core"
	"log"
	"net"
	"os"
	"runtime"
	runtimeDebug "runtime/debug"
	"runtime/metrics"
	"runtime/pprof"
	"syscall"
	"time"

	_ "ThroneCore/internal/distro/all"
	C "github.com/sagernet/sing-box/constant"
)

const (
	// Threshold is live heap after a forced GC, kept under memoryLimit:
	// that much surviving under the soft limit means the GC is thrashing
	memoryLimit           = 2 * 1024 * 1024 * 1024 // 2GB
	memoryPanicThreshold  = 1536 * 1024 * 1024     // 1.5GB
	memoryCheckInterval   = 2 * time.Second
	memoryForcedGCBackoff = 30 * time.Second
)

// liveHeap avoids HeapAlloc, which also counts unswept garbage and sawtooths
// up to the GC target (live set x GOGC, capped by memoryLimit),
// so a bare threshold on it fires on a perfectly healthy heap
func liveHeap() uint64 {
	sample := []metrics.Sample{{Name: "/gc/heap/live:bytes"}}
	metrics.Read(sample)
	return sample[0].Value.Uint64()
}

// watchMemory takes the core down when the live heap runs away.
//
// It runs in its own goroutine, so a panic here never reaches main()'s recover:
// unrecovered it would abort the process with no unwind, leaving the system DNS
// pointing at a dead TUN and the extra process orphaned. Recover here and hand
// the exit to the same path every other fatal outcome uses.
func watchMemory() {
	defer func() {
		if r := recover(); r != nil {
			emergencyExit(exitCodeWatchdog, "memory watchdog: %v", r)
		}
	}()
	for {
		time.Sleep(memoryCheckInterval)

		if liveHeap() < memoryPanicThreshold {
			continue
		}

		// The metric is only as fresh as the last cycle, and one that ran
		// during a burst can mark short-lived objects as live
		runtimeDebug.FreeOSMemory()
		live := liveHeap()
		if live < memoryPanicThreshold {
			// FreeOSMemory is stop-the-world, do not repeat it every tick
			// while a busy core legitimately sits near the threshold
			time.Sleep(memoryForcedGCBackoff)
			continue
		}

		log.Printf("memory watchdog: %d MiB live after a forced GC, %d goroutines",
			live>>20, runtime.NumGoroutine())
		if path, err := writeHeapProfile(); err != nil {
			log.Printf("memory watchdog: could not write heap profile: %v", err)
		} else {
			log.Printf("memory watchdog: heap profile written to %s", path)
		}
		panic(fmt.Sprintf("Live heap reached %d MiB after a forced GC, this is not normal", live>>20))
	}
}

func writeHeapProfile() (string, error) {
	// Core runs privileged: a clock-derived name is guessable, and a symlink
	// planted at that path turns this into a root-owned write anywhere
	f, err := os.CreateTemp("", "throne-core-heap-*.pprof")
	if err != nil {
		return "", err
	}
	defer f.Close()
	if err = pprof.WriteHeapProfile(f); err != nil {
		return "", err
	}
	return f.Name(), f.Sync()
}

func RunCore() {
	// A start or a close that will not unwind must still try the teardown before
	// it leaves: boxmain cannot import package main, and emergencyExit has a
	// deadline, so the policy travels the other way as a hook (V2-119).
	// Set before the first Create(), which is the only thing that can call it.
	boxmain.Fatalf = func(msg string) {
		emergencyExit(exitCodeStartup, "%s", msg)
	}

	installSignalTeardown()

	socketName := os.Getenv("THRONE_CORE_SOCKET")
	if socketName == "" {
		// Before anything is installed on the machine, but the exit still goes
		// through one path so "how did the core die" has a single answer.
		emergencyExit(exitCodeStartup, "THRONE_CORE_SOCKET not set")
	}
	debug = os.Getenv("THRONE_CORE_DEBUG") == "1"

	parentcheck.CheckParentProcess()

	// Exit when parent dies
	go func() {
		parent, err := os.FindProcess(parentcheck.ParentPID)
		if err != nil {
			emergencyExit(exitCodeStartup, "find parent: %v", err)
		}
		if runtime.GOOS == "windows" {
			state, err := parent.Wait()
			// Wait returns when the parent is gone, which is the expected way
			// out of this goroutine. A3-09 (agent 3, wave 1): err is nil on a
			// normal exit, and printing it unconditionally used to leave a
			// confusing "<nil>" as the core's last words — split the branches.
			if err != nil {
				emergencyExit(0, "parent exited: %v %v", state, err)
			}
			emergencyExit(0, "parent exited: %v", state)
		} else {
			for {
				time.Sleep(time.Second * 10)
				err = parent.Signal(syscall.Signal(0))
				if err != nil {
					emergencyExit(0, "parent exited: %v", err)
				}
			}
		}
	}()

	boxmain.DisableColor()

	// Connect to GUI IPC socket, retry up to 10 times.
	//
	// A peer mismatch is not retried. Every other failure is a dial that might
	// succeed on the next attempt; this one means the socket belongs to a
	// process that is not our parent, so ten retries would be ten more chances
	// to talk to the wrong process. The check itself lives in ipc.ConnectIPC,
	// which now returns instead of exiting — the retry policy is the caller's
	// to set (rev/4_V7.md V2-118).
	var conn net.Conn
	var err error
	for i := 0; i < 10; i++ {
		conn, err = ipc.ConnectIPC(socketName, parentcheck.ParentPID)
		if err == nil {
			break
		}
		if ipc.IsPeerMismatch(err) {
			emergencyExit(exitCodeStartup, "refusing the GUI socket: %v", err)
		}
		log.Printf("IPC connect attempt %d/10 failed: %v", i+1, err)
		time.Sleep(500 * time.Millisecond)
	}
	if err != nil {
		emergencyExit(exitCodeStartup, "failed to connect to GUI socket after 10 attempts: %v", err)
	}

	fmt.Println("Core Has Successfully Connected to PHANTOM!")
	runDispatch(conn)
}

func main() {
	defer func() {
		if err := recover(); err != nil {
			// The exit code is all the GUI has to tell a panic from a clean stop.
			fmt.Fprintf(os.Stderr, "Core panicked: %v\n%s\n", err, runtimeDebug.Stack())
			emergencyExit(exitCodePanic, "Core panicked")
		}
	}()
	fmt.Println("sing-box:", C.Version)
	fmt.Println("Xray-core:", core.Version())
	fmt.Println()
	runtimeDebug.SetMemoryLimit(memoryLimit)
	raiseProcessPriority()
	go watchMemory()

	RunCore()
	return
}
