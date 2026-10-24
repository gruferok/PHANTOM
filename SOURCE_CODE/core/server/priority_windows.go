//go:build windows

package main

import (
	"log"

	"golang.org/x/sys/windows"
)

// The core forwards every packet of the machine, so it has to win the CPU
// against whatever else is running: a VM booting, a build, a game in the
// foreground with its scheduler boost. At NORMAL it queues behind all of that
// and the tunnel turns into timeouts under load - which is how the user ended
// up setting REALTIME by hand on both processes. HIGH is what WireGuard's
// tunnel service runs at; REALTIME would let a GC burst stall the whole
// system, including the drivers the tunnel depends on.
func raiseProcessPriority() {
	if err := windows.SetPriorityClass(windows.CurrentProcess(), windows.HIGH_PRIORITY_CLASS); err != nil {
		log.Printf("core: could not raise process priority to HIGH: %v", err)
		return
	}
	log.Println("core: process priority set to HIGH")
}
