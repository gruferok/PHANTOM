package phantomcore

import (
	"sync"
	"syscall"

	"ThroneCore/internal/xray"

	E "github.com/sagernet/sing/common/exceptions"
	"github.com/xtls/xray-core/core"
	// Xray features (proxies, transports, app services) register themselves on
	// import; the desktop gets them through internal/distro/all, which also pulls
	// in boxdns and so is off limits here.
	_ "github.com/xtls/xray-core/main/distro/all"
	"github.com/xtls/xray-core/transport/internet"
)

// Xray dials with its own system dialer, not through sing-box, so its sockets
// need protecting separately: without it they would be routed into our own tun
// and loop. Xray keeps dialer controllers in a process-wide list, so one
// controller is registered once and protects through whichever Platform the
// running session gave.
var (
	xrayProtectOnce sync.Once
	xrayProtectMu   sync.RWMutex
	xrayProtectWith Platform
)

func setXrayProtector(platform Platform) {
	xrayProtectMu.Lock()
	xrayProtectWith = platform
	xrayProtectMu.Unlock()
}

func xrayDialerController(network, address string, conn syscall.RawConn) error {
	xrayProtectMu.RLock()
	platform := xrayProtectWith
	xrayProtectMu.RUnlock()
	if platform == nil {
		return nil
	}
	return protectRawConn(platform, conn)
}

func registerXrayProtector() error {
	var err error
	xrayProtectOnce.Do(func() {
		err = internet.RegisterDialerController(xrayDialerController)
	})
	return err
}

// startXray builds and starts an Xray instance whose outbound sockets bypass the
// tunnel. The controller is registered before the instance exists, so no dial
// can precede it.
func startXray(config string, platform Platform) (*core.Instance, error) {
	if platform != nil {
		if err := registerXrayProtector(); err != nil {
			return nil, E.Cause(err, "register xray socket protector")
		}
		setXrayProtector(platform)
	}
	instance, err := xray.CreateXrayInstance(config)
	if err != nil {
		return nil, E.Cause(err, "create xray")
	}
	if err = instance.Start(); err != nil {
		_ = instance.Close()
		return nil, E.Cause(err, "start xray")
	}
	return instance, nil
}
