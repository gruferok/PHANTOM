package process

import (
	"context"
	"net/netip"
	"sync"
	"syscall"
	"time"

	"github.com/sagernet/sing-box/adapter"
	E "github.com/sagernet/sing/common/exceptions"
	N "github.com/sagernet/sing/common/network"
	"github.com/sagernet/sing/common/winiphlpapi"

	"golang.org/x/sys/windows"
)

var _ Searcher = (*windowsSearcher)(nil)

// PHANTOM: a rule that captures an application by name (`process_name` /
// `package_name`) used to cost a full-system TCP table enumeration per connection.
// `winiphlpapi.FindPid` calls GetExtendedTcpTable, which asks Windows for the whole
// table (a fresh allocate + copy + walk), and it did that for every connection,
// because the router's own process cache is keyed by the connection's local port,
// which is unique per connection. With a capture rule in place a busy browser opened
// hundreds of connections a second and pinned a core.
//
// The table is now read at most once per [tableTTL], indexed once into a map, and
// reused for every lookup in that window. Correctness is kept by reloading on a
// miss: a connection younger than the snapshot is not in it, so a miss re-reads the
// table one time before giving up. When no capture rule is configured the router
// never asks, so this costs nothing.
const (
	tableTTL     = 250 * time.Millisecond
	pathTTL      = 30 * time.Second
	pathCacheMax = 1024
)

type windowsSearcher struct {
	mu     sync.Mutex
	tcp4   map[netip.AddrPort]uint32
	tcp4At time.Time
	tcp6   map[netip.AddrPort]uint32
	tcp6At time.Time
	paths  map[uint32]cachedPath

	// Table readers and the clock, so the caching above can be tested without
	// touching the real TCP table (searcher_windows_test.go).
	fetchTCP4 func() ([]winiphlpapi.MibTcpRowOwnerPid, error)
	fetchTCP6 func() ([]winiphlpapi.MibTcp6RowOwnerPid, error)
	now       func() time.Time
}

type cachedPath struct {
	path string
	at   time.Time
}

func NewSearcher(_ Config) (Searcher, error) {
	err := initWin32API()
	if err != nil {
		return nil, E.Cause(err, "init win32 api")
	}
	return &windowsSearcher{
		paths:     make(map[uint32]cachedPath),
		fetchTCP4: winiphlpapi.GetExtendedTcpTable,
		fetchTCP6: winiphlpapi.GetExtendedTcp6Table,
		now:       time.Now,
	}, nil
}

func initWin32API() error {
	return winiphlpapi.LoadExtendedTable()
}

func (s *windowsSearcher) ResetCache() {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.tcp4, s.tcp4At = nil, time.Time{}
	s.tcp6, s.tcp6At = nil, time.Time{}
	s.paths = make(map[uint32]cachedPath)
}

func (s *windowsSearcher) Close() error {
	return nil
}

func (s *windowsSearcher) FindProcessInfo(ctx context.Context, network string, source netip.AddrPort, destination netip.AddrPort) (*adapter.ConnectionOwner, error) {
	pid, err := s.findPid(network, source)
	if err != nil {
		return nil, err
	}
	path, err := s.processPath(pid)
	if err != nil {
		return &adapter.ConnectionOwner{ProcessID: pid, UserId: -1}, err
	}
	return &adapter.ConnectionOwner{ProcessID: pid, ProcessPath: path, UserId: -1}, nil
}

// findPid answers from the cached table when it can, and re-reads the table once on
// a miss so a connection that started after the snapshot is still found.
func (s *windowsSearcher) findPid(network string, source netip.AddrPort) (uint32, error) {
	// UDP sockets are long-lived and their table is small, so the shared helper is
	// both correct and cheap there. It also covers the unspecified-address rows
	// ("0.0.0.0:port" / "[::]:port") that this per-source index does not model.
	if N.NetworkName(network) != N.NetworkTCP {
		return winiphlpapi.FindPid(network, source)
	}
	if !source.IsValid() || source.Addr().IsUnspecified() {
		return winiphlpapi.FindPid(network, source)
	}

	s.mu.Lock()
	defer s.mu.Unlock()
	is4 := source.Addr().Is4()
	pid, ok, err := s.lookupLocked(source, is4, false)
	if err != nil {
		return 0, err
	}
	if ok && pid != 0 {
		return pid, nil
	}
	// PHANTOM: Not in the snapshot, or only a cached PID 0 (TIME_WAIT / :System Idle Process):
	// re-read once in case a live socket just opened or reused this local port.
	pid, ok, err = s.lookupLocked(source, is4, true)
	if err != nil {
		return 0, err
	}
	if ok {
		return pid, nil
	}
	return 0, E.New("process not found for ", source)
}

func (s *windowsSearcher) lookupLocked(source netip.AddrPort, is4 bool, forceReload bool) (uint32, bool, error) {
	if is4 {
		if forceReload || s.tcp4 == nil || s.now().Sub(s.tcp4At) > tableTTL {
			table, err := s.fetchTCP4()
			if err != nil {
				return 0, false, err
			}
			s.tcp4, s.tcp4At = indexTCP4(table), s.now()
		}
		pid, ok := s.tcp4[source]
		return pid, ok, nil
	}
	if forceReload || s.tcp6 == nil || s.now().Sub(s.tcp6At) > tableTTL {
		table, err := s.fetchTCP6()
		if err != nil {
			return 0, false, err
		}
		s.tcp6, s.tcp6At = indexTCP6(table), s.now()
	}
	pid, ok := s.tcp6[source]
	return pid, ok, nil
}

// indexTCP4 keys one table snapshot by the only thing the table can answer:
// the local address and port. Destination is left out because Windows rows
// carry it, but the lookup never receives a unique one (the router's cache is
// per connection, this one is per local port).
func indexTCP4(table []winiphlpapi.MibTcpRowOwnerPid) map[netip.AddrPort]uint32 {
	index := make(map[netip.AddrPort]uint32, len(table))
	for _, row := range table {
		key := netip.AddrPortFrom(winiphlpapi.DwordToAddr(row.DwLocalAddr), winiphlpapi.DwordToPort(row.DwLocalPort))
		// PHANTOM: TIME_WAIT / closing rows carry DwOwningPid == 0 (:System Idle Process).
		// Never let a PID-0 row overwrite a live process owning the same local address:port.
		if row.DwOwningPid == 0 {
			if existing, exists := index[key]; exists && existing != 0 {
				continue
			}
		}
		index[key] = row.DwOwningPid
	}
	return index
}

func indexTCP6(table []winiphlpapi.MibTcp6RowOwnerPid) map[netip.AddrPort]uint32 {
	index := make(map[netip.AddrPort]uint32, len(table))
	for _, row := range table {
		key := netip.AddrPortFrom(netip.AddrFrom16(row.UcLocalAddr), winiphlpapi.DwordToPort(row.DwLocalPort))
		// PHANTOM: TIME_WAIT / closing rows carry DwOwningPid == 0 (:System Idle Process).
		// Never let a PID-0 row overwrite a live process owning the same local address:port.
		if row.DwOwningPid == 0 {
			if existing, exists := index[key]; exists && existing != 0 {
				continue
			}
		}
		index[key] = row.DwOwningPid
	}
	return index
}

// processPath memoises getProcessPath: opening the process and reading its image
// name is two syscalls per connection, for an answer that only changes when a pid is
// reused by a different program.
func (s *windowsSearcher) processPath(pid uint32) (string, error) {
	s.mu.Lock()
	if entry, ok := s.paths[pid]; ok && s.now().Sub(entry.at) < pathTTL {
		s.mu.Unlock()
		return entry.path, nil
	}
	s.mu.Unlock()

	path, err := getProcessPath(pid)
	if err != nil {
		return "", err
	}
	s.mu.Lock()
	if len(s.paths) >= pathCacheMax {
		// Bounded: a long-lived VPN must not grow this without limit. Dropping the
		// map is enough — every entry is one cache miss away from being rebuilt.
		s.paths = make(map[uint32]cachedPath)
	}
	s.paths[pid] = cachedPath{path: path, at: s.now()}
	s.mu.Unlock()
	return path, nil
}

func getProcessPath(pid uint32) (string, error) {
	switch pid {
	case 0:
		return ":System Idle Process", nil
	case 4:
		return ":System", nil
	}
	handle, err := windows.OpenProcess(windows.PROCESS_QUERY_LIMITED_INFORMATION, false, pid)
	if err != nil {
		return "", err
	}
	defer windows.CloseHandle(handle)
	size := uint32(syscall.MAX_LONG_PATH)
	buf := make([]uint16, syscall.MAX_LONG_PATH)
	err = windows.QueryFullProcessImageName(handle, 0, &buf[0], &size)
	if err != nil {
		return "", err
	}
	return windows.UTF16ToString(buf[:size]), nil
}
