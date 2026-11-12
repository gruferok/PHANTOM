package phantomcore

// The Android side of the core, in the shape libbox gives it
// (core/third_party/sing-box/experimental/libbox: platform.go, service.go, tun.go,
// monitor.go, iterator.go). Only what an Android VpnService implements is kept;
// the types are redeclared here because gomobile exports only this package.

import (
	"net/netip"
	"os"
	"sync"
	"syscall"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common"
	"github.com/sagernet/sing/common/control"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/logger"
	"github.com/sagernet/sing/common/x/list"
)

// Platform is implemented by the app (VpnService). Method for method it is
// libbox.PlatformInterface, cut to what Android implements.
type Platform interface {
	UsePlatformAutoDetectInterfaceControl() bool
	// AutoDetectInterfaceControl is VpnService.protect(fd): the socket goes past the tunnel.
	AutoDetectInterfaceControl(fd int32) error
	// OpenTun builds the VpnService.Builder from options and returns the established fd. The core
	// works on a dup of it, so the app keeps the ParcelFileDescriptor and closes it after Stop.
	OpenTun(options TunOptions) (int32, error)
	FindConnectionOwner(ipProtocol int32, sourceAddress string, sourcePort int32, destinationAddress string, destinationPort int32) (*ConnectionOwner, error)
	PackageNameByUid(uid int32) (string, error)
	UIDByPackageName(packageName string) (int32, error)
	StartDefaultInterfaceMonitor(listener InterfaceUpdateListener) error
	CloseDefaultInterfaceMonitor(listener InterfaceUpdateListener) error
	GetInterfaces() (NetworkInterfaceIterator, error)
	UnderNetworkExtension() bool
	IncludeAllNetworks() bool
	ReadWIFIState() *WIFIState
	ClearDNSCache()
	SendNotification(notification *Notification) error
}

type StringIterator interface {
	Len() int32
	HasNext() bool
	Next() string
}

type ConnectionOwner struct {
	UserId      int32
	UserName    string
	ProcessPath string
}

type InterfaceUpdateListener interface {
	UpdateDefaultInterface(interfaceName string, interfaceIndex int32, isExpensive bool, isConstrained bool)
}

const (
	InterfaceTypeWIFI     = int32(C.InterfaceTypeWIFI)
	InterfaceTypeCellular = int32(C.InterfaceTypeCellular)
	InterfaceTypeEthernet = int32(C.InterfaceTypeEthernet)
	InterfaceTypeOther    = int32(C.InterfaceTypeOther)
)

type NetworkInterface struct {
	Index     int32
	MTU       int32
	Name      string
	Addresses StringIterator
	Flags     int32

	Type      int32
	DNSServer StringIterator
	Gateway   StringIterator
	Metered   bool
}

type NetworkInterfaceIterator interface {
	Next() *NetworkInterface
	HasNext() bool
}

type WIFIState struct {
	SSID  string
	BSSID string
}

func NewWIFIState(wifiSSID string, wifiBSSID string) *WIFIState {
	return &WIFIState{wifiSSID, wifiBSSID}
}

type Notification struct {
	Identifier string
	TypeName   string
	TypeID     int32
	Title      string
	Subtitle   string
	Body       string
	OpenURL    string
}

// iterator is libbox's generic iterator: gomobile sees it only through the
// exported iterator interfaces.
type iterator[T any] struct {
	values []T
}

func newIterator[T any](values []T) *iterator[T] {
	return &iterator[T]{values}
}

func (i *iterator[T]) Len() int32 {
	return int32(len(i.values))
}

func (i *iterator[T]) HasNext() bool {
	return len(i.values) > 0
}

func (i *iterator[T]) Next() T {
	if len(i.values) == 0 {
		return common.DefaultValue[T]()
	}
	nextValue := i.values[0]
	i.values = i.values[1:]
	return nextValue
}

type abstractIterator[T any] interface {
	Next() T
	HasNext() bool
}

func iteratorToArray[T any](iterator abstractIterator[T]) []T {
	if iterator == nil {
		return nil
	}
	var values []T
	for iterator.HasNext() {
		values = append(values, iterator.Next())
	}
	return values
}

var _ adapter.PlatformInterface = (*platformAdapter)(nil)

// platformAdapter is libbox's platformInterfaceWrapper over our Platform. One per
// box: Initialize binds it to that box's network manager.
type platformAdapter struct {
	iif                    Platform
	networkManager         adapter.NetworkManager
	myTunName              string
	myTunAddress           []netip.Addr
	defaultInterfaceAccess sync.Mutex
	defaultInterface       *control.Interface
	isExpensive            bool
	isConstrained          bool
}

func newPlatformAdapter(platform Platform) *platformAdapter {
	return &platformAdapter{iif: platform}
}

func (w *platformAdapter) Initialize(networkManager adapter.NetworkManager) error {
	w.networkManager = networkManager
	return nil
}

func (w *platformAdapter) UsePlatformAutoDetectInterfaceControl() bool {
	return w.iif.UsePlatformAutoDetectInterfaceControl()
}

func (w *platformAdapter) AutoDetectInterfaceControl(fd int) error {
	return w.iif.AutoDetectInterfaceControl(int32(fd))
}

func (w *platformAdapter) UsePlatformInterface() bool {
	return true
}

func (w *platformAdapter) OpenInterface(options *tun.Options, platformOptions option.TunPlatformOptions) (tun.Tun, error) {
	if len(options.IncludeUID) > 0 || len(options.ExcludeUID) > 0 {
		return nil, E.New("platform: unsupported uid options")
	}
	if len(options.IncludeAndroidUser) > 0 {
		return nil, E.New("platform: unsupported android_user option")
	}
	routeRanges, err := options.BuildAutoRouteRanges(true)
	if err != nil {
		return nil, err
	}
	tunFd, err := w.iif.OpenTun(&tunOptions{options, routeRanges, platformOptions})
	if err != nil {
		return nil, err
	}
	options.Name, err = getTunnelName(tunFd)
	if err != nil {
		return nil, E.Cause(err, "query tun name")
	}
	options.InterfaceMonitor.RegisterMyInterface(options.Name)
	dupFd, err := dup(int(tunFd))
	if err != nil {
		return nil, E.Cause(err, "dup tun file descriptor")
	}
	options.FileDescriptor = dupFd
	// Which numbers the tunnel holds: the app once died on a double close of fd 93 while the core
	// stopped (fdsan), and the next such report can only be matched against these.
	if options.Logger != nil {
		options.Logger.Info("tun fd ", tunFd, ", the core works on its dup ", dupFd)
	}
	w.myTunName = options.Name
	w.myTunAddress = myTunAddress(options)
	return tun.New(*options)
}

func (w *platformAdapter) ProcessPlatformOptions(options option.TunPlatformOptions) error {
	return nil
}

func myTunAddress(options *tun.Options) []netip.Addr {
	addresses := make([]netip.Addr, 0, len(options.Inet4Address)+len(options.Inet6Address))
	for _, prefix := range options.Inet4Address {
		addresses = append(addresses, prefix.Addr())
	}
	for _, prefix := range options.Inet6Address {
		addresses = append(addresses, prefix.Addr())
	}
	return addresses
}

func (w *platformAdapter) MyInterfaceAddress() []netip.Addr {
	return w.myTunAddress
}

func (w *platformAdapter) UsePlatformDefaultInterfaceMonitor() bool {
	return true
}

func (w *platformAdapter) CreateDefaultInterfaceMonitor(logger logger.Logger) tun.DefaultInterfaceMonitor {
	return &platformDefaultInterfaceMonitor{
		platformAdapter: w,
		logger:          logger,
	}
}

func (w *platformAdapter) UsePlatformNetworkInterfaces() bool {
	return true
}

func (w *platformAdapter) NetworkInterfaces() ([]adapter.NetworkInterface, error) {
	interfaceIterator, err := w.iif.GetInterfaces()
	if err != nil {
		return nil, err
	}
	var interfaces []adapter.NetworkInterface
	for _, netInterface := range iteratorToArray[*NetworkInterface](interfaceIterator) {
		w.defaultInterfaceAccess.Lock()
		isDefault := netInterface.Name != w.myTunName && w.defaultInterface != nil && int(netInterface.Index) == w.defaultInterface.Index
		w.defaultInterfaceAccess.Unlock()
		interfaces = append(interfaces, adapter.NetworkInterface{
			Interface: control.Interface{
				Index:     int(netInterface.Index),
				MTU:       int(netInterface.MTU),
				Name:      netInterface.Name,
				Addresses: common.Map(iteratorToArray[string](netInterface.Addresses), netip.MustParsePrefix),
				Flags:     linkFlags(uint32(netInterface.Flags)),
			},
			Type:       C.InterfaceType(netInterface.Type),
			DNSServers: iteratorToArray[string](netInterface.DNSServer),
			Gateways: common.Filter(common.Map(iteratorToArray[string](netInterface.Gateway), func(it string) netip.Addr {
				gateway, _ := netip.ParseAddr(it)
				return gateway.Unmap().WithZone("")
			}), netip.Addr.IsValid),
			Expensive:   netInterface.Metered || isDefault && w.isExpensive,
			Constrained: isDefault && w.isConstrained,
		})
	}
	interfaces = common.UniqBy(interfaces, func(it adapter.NetworkInterface) string {
		return it.Name
	})
	return interfaces, nil
}

func (w *platformAdapter) UnderNetworkExtension() bool {
	return w.iif.UnderNetworkExtension()
}

func (w *platformAdapter) NetworkExtensionIncludeAllNetworks() bool {
	return w.iif.IncludeAllNetworks()
}

func (w *platformAdapter) ClearDNSCache() {
	w.iif.ClearDNSCache()
}

func (w *platformAdapter) RequestPermissionForWIFIState() error {
	return nil
}

func (w *platformAdapter) UsePlatformWIFIMonitor() bool {
	return true
}

func (w *platformAdapter) ReadWIFIState() adapter.WIFIState {
	wifiState := w.iif.ReadWIFIState()
	if wifiState == nil {
		return adapter.WIFIState{}
	}
	return (adapter.WIFIState)(*wifiState)
}

func (w *platformAdapter) UsePlatformConnectionOwnerFinder() bool {
	return true
}

// FindConnectionOwner asks the app for the owner uid (Android 10+ has no procfs
// for that) and resolves the package name, which `package_name` rules match on.
func (w *platformAdapter) FindConnectionOwner(request *adapter.FindConnectionOwnerRequest) (*adapter.ConnectionOwner, error) {
	result, err := w.iif.FindConnectionOwner(request.IpProtocol, request.SourceAddress, request.SourcePort, request.DestinationAddress, request.DestinationPort)
	if err != nil {
		return nil, err
	}
	if result == nil {
		return nil, E.New("platform: connection owner not found")
	}
	owner := &adapter.ConnectionOwner{
		UserId:      result.UserId,
		UserName:    result.UserName,
		ProcessPath: result.ProcessPath,
	}
	if packageName, err := w.iif.PackageNameByUid(result.UserId); err == nil && packageName != "" {
		owner.AndroidPackageNames = []string{packageName}
	}
	return owner, nil
}

func (w *platformAdapter) DisableColors() bool {
	return true
}

func (w *platformAdapter) UsePlatformNotification() bool {
	return true
}

func (w *platformAdapter) SendNotification(notification *adapter.Notification) error {
	return w.iif.SendNotification((*Notification)(notification))
}

// Not on Android: neighbor table, shell, SFTP/SSH, Tailscale, bridges.

func (w *platformAdapter) UsePlatformNeighborResolver() bool {
	return false
}

func (w *platformAdapter) StartNeighborMonitor(listener adapter.NeighborUpdateListener) error {
	return os.ErrInvalid
}

func (w *platformAdapter) CloseNeighborMonitor(listener adapter.NeighborUpdateListener) error {
	return nil
}

func (w *platformAdapter) UsePlatformShell() bool {
	return false
}

func (w *platformAdapter) CheckPlatformShell() error {
	return os.ErrInvalid
}

func (w *platformAdapter) OpenShellSession(user *adapter.PlatformUser, command string, environ []string, term string, rows int32, cols int32) (adapter.ShellSession, error) {
	return nil, os.ErrInvalid
}

func (w *platformAdapter) LookupUser(username string) (*adapter.PlatformUser, error) {
	return nil, os.ErrInvalid
}

func (w *platformAdapter) LookupSFTPServer() (string, error) {
	return "", os.ErrInvalid
}

func (w *platformAdapter) ReadSystemSSHHostKey() ([]byte, error) {
	return nil, os.ErrInvalid
}

func (w *platformAdapter) TailscaleHostname() string {
	return ""
}

func (w *platformAdapter) UsePlatformBridge() bool {
	return false
}

func (w *platformAdapter) CreateBridge(options adapter.BridgeOptions) (adapter.BridgeSession, error) {
	return nil, os.ErrInvalid
}

var (
	_ tun.DefaultInterfaceMonitor = (*platformDefaultInterfaceMonitor)(nil)
	_ InterfaceUpdateListener     = (*platformDefaultInterfaceMonitor)(nil)
)

// platformDefaultInterfaceMonitor is libbox's monitor.go: the app reports the
// default network (ConnectivityManager callback) and sing-box follows it.
type platformDefaultInterfaceMonitor struct {
	*platformAdapter
	logger                      logger.Logger
	callbacks                   list.List[tun.DefaultInterfaceUpdateCallback]
	myInterfaces                []string
	defaultInterfaceInitialized bool
}

func (m *platformDefaultInterfaceMonitor) Start() error {
	return m.iif.StartDefaultInterfaceMonitor(m)
}

func (m *platformDefaultInterfaceMonitor) Close() error {
	return m.iif.CloseDefaultInterfaceMonitor(m)
}

func (m *platformDefaultInterfaceMonitor) DefaultInterface() *control.Interface {
	m.defaultInterfaceAccess.Lock()
	defer m.defaultInterfaceAccess.Unlock()
	return m.defaultInterface
}

func (m *platformDefaultInterfaceMonitor) OverrideAndroidVPN() bool {
	return false
}

func (m *platformDefaultInterfaceMonitor) AndroidVPNEnabled() bool {
	return false
}

func (m *platformDefaultInterfaceMonitor) RegisterCallback(callback tun.DefaultInterfaceUpdateCallback) *list.Element[tun.DefaultInterfaceUpdateCallback] {
	m.defaultInterfaceAccess.Lock()
	defer m.defaultInterfaceAccess.Unlock()
	return m.callbacks.PushBack(callback)
}

func (m *platformDefaultInterfaceMonitor) UnregisterCallback(element *list.Element[tun.DefaultInterfaceUpdateCallback]) {
	m.defaultInterfaceAccess.Lock()
	defer m.defaultInterfaceAccess.Unlock()
	m.callbacks.Remove(element)
}

// UpdateDefaultInterface is called on a Java thread. libbox moves the work onto a
// Go-owned goroutine when FixAndroidStack is set; doing it always costs nothing.
func (m *platformDefaultInterfaceMonitor) UpdateDefaultInterface(interfaceName string, interfaceIndex32 int32, isExpensive bool, isConstrained bool) {
	done := make(chan struct{})
	go func() {
		m.updateDefaultInterface(interfaceName, interfaceIndex32, isExpensive, isConstrained)
		close(done)
	}()
	<-done
}

func (m *platformDefaultInterfaceMonitor) updateDefaultInterface(interfaceName string, interfaceIndex32 int32, isExpensive bool, isConstrained bool) {
	m.isExpensive = isExpensive
	m.isConstrained = isConstrained
	err := m.networkManager.UpdateInterfaces()
	if err != nil {
		m.logger.Error(E.Cause(err, "update interfaces"))
	}
	m.defaultInterfaceAccess.Lock()
	if interfaceIndex32 == -1 {
		m.defaultInterface = nil
		m.defaultInterfaceInitialized = true
		callbacks := m.callbacks.Array()
		m.defaultInterfaceAccess.Unlock()
		for _, callback := range callbacks {
			callback(nil, 0)
		}
		return
	}
	oldInterface := m.defaultInterface
	newInterface, err := m.networkManager.InterfaceFinder().ByIndex(int(interfaceIndex32))
	if err != nil {
		m.defaultInterfaceAccess.Unlock()
		m.logger.Error(E.Cause(err, "find updated interface: ", interfaceName))
		return
	}
	m.defaultInterface = newInterface
	if m.defaultInterfaceInitialized && oldInterface != nil && oldInterface.Name == m.defaultInterface.Name && oldInterface.Index == m.defaultInterface.Index {
		m.defaultInterfaceAccess.Unlock()
		return
	}
	m.defaultInterfaceInitialized = true
	callbacks := m.callbacks.Array()
	m.defaultInterfaceAccess.Unlock()
	for _, callback := range callbacks {
		callback(newInterface, 0)
	}
}

func (m *platformDefaultInterfaceMonitor) RegisterMyInterface(interfaceName string) {
	m.defaultInterfaceAccess.Lock()
	defer m.defaultInterfaceAccess.Unlock()
	m.myInterfaces = append(m.myInterfaces, interfaceName)
}

func (m *platformDefaultInterfaceMonitor) MyInterfaces() []string {
	m.defaultInterfaceAccess.Lock()
	defer m.defaultInterfaceAccess.Unlock()
	return m.myInterfaces
}

// protectRawConn applies the platform's protect to a socket before it connects.
func protectRawConn(platform Platform, conn syscall.RawConn) error {
	var protectErr error
	err := conn.Control(func(fd uintptr) {
		protectErr = platform.AutoDetectInterfaceControl(int32(fd))
	})
	if err != nil {
		return err
	}
	return protectErr
}

var _ adapter.PlatformInterface = (*probePlatformAdapter)(nil)

// probePlatformAdapter is the platform of a probe box. Its sockets are protected
// like the session's, but it must not take the app's network callback: the app
// keeps one listener, and a probe registering (then closing) its own would leave
// the running session deaf to network changes. So its monitor is passive, and
// with no platform interface list the dialers skip network strategies (which
// need that monitor) and simply protect() every socket.
type probePlatformAdapter struct {
	*platformAdapter
}

func newProbePlatformAdapter(platform Platform) *probePlatformAdapter {
	return &probePlatformAdapter{newPlatformAdapter(platform)}
}

func (w *probePlatformAdapter) UsePlatformNetworkInterfaces() bool {
	return false
}

func (w *probePlatformAdapter) CreateDefaultInterfaceMonitor(logger logger.Logger) tun.DefaultInterfaceMonitor {
	return &passiveInterfaceMonitor{}
}

var _ tun.DefaultInterfaceMonitor = (*passiveInterfaceMonitor)(nil)

// passiveInterfaceMonitor knows no default interface and never reports one.
type passiveInterfaceMonitor struct {
	access       sync.Mutex
	callbacks    list.List[tun.DefaultInterfaceUpdateCallback]
	myInterfaces []string
}

func (m *passiveInterfaceMonitor) Start() error { return nil }

func (m *passiveInterfaceMonitor) Close() error { return nil }

func (m *passiveInterfaceMonitor) DefaultInterface() *control.Interface { return nil }

func (m *passiveInterfaceMonitor) OverrideAndroidVPN() bool { return false }

func (m *passiveInterfaceMonitor) AndroidVPNEnabled() bool { return false }

func (m *passiveInterfaceMonitor) RegisterCallback(callback tun.DefaultInterfaceUpdateCallback) *list.Element[tun.DefaultInterfaceUpdateCallback] {
	m.access.Lock()
	defer m.access.Unlock()
	return m.callbacks.PushBack(callback)
}

func (m *passiveInterfaceMonitor) UnregisterCallback(element *list.Element[tun.DefaultInterfaceUpdateCallback]) {
	m.access.Lock()
	defer m.access.Unlock()
	m.callbacks.Remove(element)
}

func (m *passiveInterfaceMonitor) RegisterMyInterface(interfaceName string) {
	m.access.Lock()
	defer m.access.Unlock()
	m.myInterfaces = append(m.myInterfaces, interfaceName)
}

func (m *passiveInterfaceMonitor) MyInterfaces() []string {
	m.access.Lock()
	defer m.access.Unlock()
	return m.myInterfaces
}
