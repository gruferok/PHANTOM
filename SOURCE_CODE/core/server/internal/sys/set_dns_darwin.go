package sys

import (
	tun "github.com/sagernet/sing-tun"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/shell"
	"strings"
)

func SetSystemDNS(addr string, interfaceMonitor tun.DefaultInterfaceMonitor) error {
	interfaceName := interfaceMonitor.DefaultInterface().Name
	interfaceDisplayName, err := getInterfaceDisplayName(interfaceName)
	if err != nil {
		return err
	}

	// networksetup commits through configd; only its plist backup copy needs root, so its
	// "Permission denied" is noise unless the command itself failed.
	output, err := shell.Exec("/usr/sbin/networksetup", "-setdnsservers", interfaceDisplayName, addr).Read()
	if err != nil {
		if output = strings.TrimSpace(output); output != "" {
			return E.Cause(err, output)
		}
		return err
	}

	return nil
}

func getInterfaceDisplayName(name string) (string, error) {
	content, err := shell.Exec("/usr/sbin/networksetup", "-listallhardwareports").ReadOutput()
	if err != nil {
		return "", err
	}
	for _, deviceSpan := range strings.Split(string(content), "Ethernet Address") {
		if strings.Contains(deviceSpan, "Device: "+name) {
			substr := "Hardware Port: "
			// V2-115: a changed networksetup output format must surface as
			// "not found", not as a slice with a -1 bound (the second Index
			// below panics on it).
			start := strings.Index(deviceSpan, substr)
			if start < 0 {
				break
			}
			deviceSpan = deviceSpan[start+len(substr):]
			end := strings.Index(deviceSpan, "\n")
			if end < 0 {
				break
			}
			return deviceSpan[:end], nil
		}
	}
	return "", E.New(name, " not found in networksetup -listallhardwareports")
}
