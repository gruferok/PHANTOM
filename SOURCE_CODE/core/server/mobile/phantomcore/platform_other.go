//go:build !linux

package phantomcore

// The package targets Android; this lets it build and test on the desktop, where
// no Platform is ever given a tun to open.

import (
	"net"
	"os"
)

func getTunnelName(fd int32) (string, error) {
	return "", os.ErrInvalid
}

func dup(fd int) (nfd int, err error) {
	return 0, os.ErrInvalid
}

func linkFlags(rawFlags uint32) net.Flags {
	return 0
}
