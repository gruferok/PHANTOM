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
	"os/signal"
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

// watchMemory takes the core down when the live heap runs away
func watchMemory() {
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
		// V2-101: a panic in this goroutine is not recovered by main()'s defer
		// and would skip the Stop cleanup; exit through the graceful path with
		// the same code 2 the GUI uses to tell a crash from a clean stop.
		gracefulShutdown(fmt.Sprintf("memory watchdog: live heap reached %d MiB after a forced GC, this is not normal", live>>20), 2)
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
	socketName := os.Getenv("THRONE_CORE_SOCKET")
	if socketName == "" {
		log.Fatal("THRONE_CORE_SOCKET not set")
	}
	debug = os.Getenv("THRONE_CORE_DEBUG") == "1"

	parentcheck.CheckParentProcess()

	// Exit when parent dies
	go func() {
		parent, err := os.FindProcess(parentcheck.ParentPID)
		if err != nil {
			log.Fatalln("find parent:", err)
		}
		if runtime.GOOS == "windows" {
			state, err := parent.Wait()
			// Wait returns when the parent is gone, which is the expected way
			// out of this goroutine; err is nil for a normal exit and would
			// only add a confusing "<nil>" to the last log line.
			// V2-101: the core is running by now, so these exits go through
			// the graceful path (Stop cleanup) instead of a bare log.Fatalln.
			if err != nil {
				gracefulShutdown(fmt.Sprintf("parent exited: %v %v", state, err), 1)
			}
			gracefulShutdown(fmt.Sprintf("parent exited: %v", state), 1)
		} else {
			for {
				time.Sleep(time.Second * 10)
				err = parent.Signal(syscall.Signal(0))
				if err != nil {
					gracefulShutdown(fmt.Sprintf("parent exited: %v", err), 1)
				}
			}
		}
	}()

	boxmain.DisableColor()

	// Connect to GUI IPC socket, retry up to 10 times
	var conn net.Conn
	var err error
	for i := 0; i < 10; i++ {
		conn, err = ipc.ConnectIPC(socketName, parentcheck.ParentPID)
		if err == nil {
			break
		}
		log.Printf("IPC connect attempt %d/10 failed: %v", i+1, err)
		time.Sleep(500 * time.Millisecond)
	}
	if err != nil {
		log.Fatalf("failed to connect to GUI socket after 10 attempts: %v", err)
	}

	fmt.Println("Core Has Successfully Connected to PHANTOM!")

	// V2-101: the desktop core runs the RPC path here, not boxmain's run(), so
	// without this a SIGTERM would kill it with the system DNS still set. The
	// handler stays for the whole process life; boxmain.Create's short-lived
	// registration is unaffected (Notify fans out to every channel).
	osSignals := make(chan os.Signal, 1)
	signal.Notify(osSignals, os.Interrupt, syscall.SIGTERM)
	go func() {
		if sig, ok := <-osSignals; ok {
			gracefulShutdown(fmt.Sprintf("signal %v received, exiting", sig), 1)
		}
	}()

	runDispatch(conn)
}

func main() {
	defer func() {
		if err := recover(); err != nil {
			// The exit code is all the GUI has to tell a panic from a clean stop.
			fmt.Fprintf(os.Stderr, "Core panicked: %v\n%s\n", err, runtimeDebug.Stack())
			os.Exit(2)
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
