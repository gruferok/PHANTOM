// Package phantomcore is the PHANTOM Mobile core: the PHANTOM sing-box fork and
// Xray in one gomobile library (Java package app.phantom.core).
package phantomcore

import (
	"context"
	"fmt"
	"sync"
	"time"

	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/xray"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/xtls/xray-core/core"
)

const stopTimeout = 10 * time.Second

// session is the running instance. Everything in it is owned by Start/Stop
// under stateMu.
type session struct {
	box      *boxbox.Box
	cancel   context.CancelFunc
	platform Platform
	logs     LogSink
	// xrays holds the Xray instances by the outbound tag they serve: the one
	// Start brought up is keyed by the slot target (or "" without a slot), and
	// each swap adds its generation's. Retiring a generation closes its entry.
	xrays map[string]*core.Instance
	// retires are the pending delayed retirements of swapped-out generations.
	retires []*time.Timer
	// traffic is the traffic manager the core added for QueryStats, nil when
	// the config brought its own (see ensureTrafficManager).
	traffic *trafficcontrol.Manager
}

var (
	stateMu sync.Mutex
	running *session
)

// Start stops whatever runs, then brings up Xray (when xrayJson is not empty)
// and sing-box with configJson. platform may be nil only in Go tests with no tun
// inbound; logs may be nil, and then the log is discarded.
func Start(configJson string, xrayJson string, platform Platform, logs LogSink) (err error) {
	defer recoverError(&err)
	stateMu.Lock()
	defer stateMu.Unlock()
	stopLocked()

	var xrayInstance *core.Instance
	if xrayJson != "" {
		xrayInstance, err = startXray(xrayJson, platform)
		if err != nil {
			return err
		}
	}
	box, cancel, traffic, err := createBox(configJson, platform, logs)
	if err == nil {
		err = box.Start()
		if err != nil {
			// Start has closed the box already.
			cancel()
			closeTrafficManager(traffic)
			err = E.Cause(err, "start sing-box")
		}
	}
	if err != nil {
		if xrayInstance != nil {
			_ = xrayInstance.Close()
		}
		setXrayProtector(nil)
		return err
	}
	running = &session{box: box, cancel: cancel, platform: platform, logs: logs, xrays: map[string]*core.Instance{}, traffic: traffic}
	if xrayInstance != nil {
		var servedTag string
		if proxySlot, err := findProxySlot(box); err == nil {
			servedTag = proxySlot.Now()
		}
		running.xrays[servedTag] = xrayInstance
	}
	return nil
}

func createBox(configJson string, platform Platform, logs LogSink) (*boxbox.Box, context.CancelFunc, *trafficcontrol.Manager, error) {
	var platformInterface adapter.PlatformInterface
	if platform != nil {
		platformInterface = newPlatformAdapter(platform)
	}
	ctx := newBoxContext(platformInterface)
	options, err := parseOptions(ctx, configJson)
	if err != nil {
		return nil, nil, nil, err
	}
	ctx, cancel := context.WithCancel(ctx)
	box, err := boxbox.New(boxbox.Options{Context: ctx, Options: options})
	if err != nil {
		cancel()
		return nil, nil, nil, E.Cause(err, "create sing-box")
	}
	// Attached after New, not passed as Options.PlatformLogWriter: that option
	// also switches on the cache file, which wants a writable working directory
	// the core does not have.
	attachLogSink(box.LogFactory(), logs)
	return box, cancel, ensureTrafficManager(box), nil
}

// Stop closes sing-box (waiting up to 10 s) and then Xray. Stopping when
// nothing runs is not an error.
func Stop() (err error) {
	defer recoverError(&err)
	stateMu.Lock()
	defer stateMu.Unlock()
	stopLocked()
	return nil
}

func stopLocked() {
	current := running
	if current == nil {
		return
	}
	running = nil
	logFunc := func(v ...any) {
		if current.logs != nil {
			current.logs.Log(LogLevelInfo, fmt.Sprint(v...))
		}
	}
	for _, timer := range current.retires {
		timer.Stop()
	}
	current.box.CloseWithTimeout(current.cancel, stopTimeout, logFunc, false)
	closeTrafficManager(current.traffic)
	for _, instance := range current.xrays {
		_ = instance.Close()
	}
	setXrayProtector(nil)
}

// Check validates both configs without starting anything.
func Check(configJson string, xrayJson string) (err error) {
	defer recoverError(&err)
	ctx := newBoxContext(nil)
	options, err := parseOptions(ctx, configJson)
	if err != nil {
		return err
	}
	// Nothing runs, so nothing is worth logging.
	options.Log = &option.LogOptions{Disabled: true}
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	instance, err := boxbox.New(boxbox.Options{Context: ctx, Options: options})
	if err != nil {
		return err
	}
	_ = instance.Close()
	if xrayJson != "" {
		if err = xray.CheckXrayConfig(xrayJson); err != nil {
			return E.Cause(err, "xray config")
		}
	}
	return nil
}

func Version() string {
	return fmt.Sprintf("sing-box %s, xray %s", C.Version, core.Version())
}

// recoverError turns a panic into the returned error: a panic crossing the
// gomobile bridge would take the whole app down.
func recoverError(err *error) {
	if r := recover(); r != nil {
		*err = fmt.Errorf("phantomcore panic: %v", r)
	}
}

// runningPlatform is the Platform of the running session, or nil. Probes build
// their boxes on it so their sockets are protected too.
func runningPlatform() Platform {
	stateMu.Lock()
	defer stateMu.Unlock()
	if running == nil {
		return nil
	}
	return running.platform
}
