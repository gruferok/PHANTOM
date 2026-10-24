//go:build android || (!darwin && !linux && !windows)

// PHANTOM: Android takes the stub. Apps may not bind a NETLINK_ROUTE socket there (SELinux,
// Android 11+), and github.com/sagernet/netlink answers that failed bind by closing the fd
// while an os.File still wraps it: the file's finalizer later closes the same number again,
// by then someone else's — the tun (the VPN went deaf after three packets) or a GPU, binder
// or sqlite fd (fdsan aborted the app). Gateways come from the platform's interfaces instead.

package route

import (
	"net"
	"net/netip"
)

func systemGateways(interfaceIndex int) []netip.Addr {
	return nil
}

func systemNeighborHardwareAddresses(interfaceIndex int, addresses []netip.Addr) map[netip.Addr]net.HardwareAddr {
	return nil
}
