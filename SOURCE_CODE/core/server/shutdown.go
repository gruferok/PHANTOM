package main

import (
	"ThroneCore/gen"
	"context"
	"log"
	"os"
	"sync"
	"time"
)

// V2-101: every fatal exit path of the desktop core (IPC drop, parent death,
// memory watchdog) used to leave the machine dirty — the system DNS still
// pointed at a dead TUN, the extra process stayed orphaned — because
// log.Fatal/panic skip the Stop cleanup. gracefulShutdown runs that cleanup
// exactly once, with a hard timeout so a wedged Stop cannot hang the exit,
// and then exits with the caller's code. A second concurrent caller blocks
// in Once until the process exits inside the first one.
var shutdownOnce sync.Once

func gracefulShutdown(reason string, exitCode int) {
	shutdownOnce.Do(func() {
		log.Println(reason)
		log.Println("graceful shutdown: running Stop cleanup before exit")
		done := make(chan struct{})
		go func() {
			defer close(done)
			// A panic inside the cleanup must not skip the exit below.
			defer func() {
				if r := recover(); r != nil {
					log.Println("graceful shutdown: cleanup panicked:", r)
				}
			}()
			// The Stop RPC path owns the full teardown order and its
			// concurrency story already (lifecycleMu + retireMu, unpublished
			// box first, 2 s close timeout, DNS restore, extra process, xray).
			// It is a no-op when nothing is running.
			_, _ = globalServer.Stop(context.Background(), &gen.EmptyReq{})
		}()
		select {
		case <-done:
		case <-time.After(10 * time.Second):
			log.Println("graceful shutdown: cleanup timed out, exiting anyway")
		}
		os.Exit(exitCode)
	})
}
