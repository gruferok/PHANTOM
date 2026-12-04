package process

import (
	"math/bits"
	"net/netip"
	"testing"
	"time"

	"github.com/sagernet/sing/common/winiphlpapi"
)

// dwordAddr/dwordPort build the raw table fields the way Windows lays them out:
// the IPv4 address as a little-endian dword and the port in the high half of a
// dword, which is what winiphlpapi.DwordToAddr/DwordToPort decode.
func dwordAddr(address string) uint32 {
	addr := netip.MustParseAddr(address).As4()
	return uint32(addr[0]) | uint32(addr[1])<<8 | uint32(addr[2])<<16 | uint32(addr[3])<<24
}

func dwordPort(port uint16) uint32 {
	// Windows keeps the port in network byte order inside the dword, so on a
	// little-endian machine the raw value is the byte-swapped port.
	return uint32(bits.ReverseBytes16(port))
}

func tcp4Row(address string, port uint16, pid uint32) winiphlpapi.MibTcpRowOwnerPid {
	return winiphlpapi.MibTcpRowOwnerPid{
		DwLocalAddr: dwordAddr(address),
		DwLocalPort: dwordPort(port),
		DwOwningPid: pid,
	}
}

// newTestSearcher returns a searcher whose table reads are counted instead of
// performed, and whose clock the test moves by hand.
func newTestSearcher(fetches *int, table []winiphlpapi.MibTcpRowOwnerPid) (*windowsSearcher, *time.Time) {
	now := time.Unix(1_700_000_000, 0)
	return &windowsSearcher{
		paths: make(map[uint32]cachedPath),
		fetchTCP4: func() ([]winiphlpapi.MibTcpRowOwnerPid, error) {
			*fetches++
			return table, nil
		},
		fetchTCP6: func() ([]winiphlpapi.MibTcp6RowOwnerPid, error) {
			*fetches++
			return nil, nil
		},
		now: func() time.Time { return now },
	}, &now
}

// A busy browser opens connections far faster than the table needs re-reading:
// answering N lookups from one snapshot is the whole point of the cache.
func TestRepeatedLookupsReadTheTableOnce(t *testing.T) {
	fetches := 0
	searcher, _ := newTestSearcher(&fetches, []winiphlpapi.MibTcpRowOwnerPid{
		tcp4Row("192.168.1.10", 50001, 1111),
		tcp4Row("192.168.1.10", 50002, 2222),
	})

	for _, port := range []uint16{50001, 50002, 50001} {
		pid, err := searcher.findPid("tcp", netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), port))
		if err != nil {
			t.Fatalf("findPid(port %d) = %v", port, err)
		}
		if pid == 0 {
			t.Fatalf("findPid(port %d) = 0, want the owning pid", port)
		}
	}
	if fetches != 1 {
		t.Fatalf("read the table %d times for three lookups, want 1", fetches)
	}
}

// A connection opened after the snapshot is not in it. A miss must re-read once,
// not report "no process" - that would make a capture rule drop new connections.
func TestMissReloadsTheTableOnce(t *testing.T) {
	fetches := 0
	searcher, _ := newTestSearcher(&fetches, nil)
	table := []winiphlpapi.MibTcpRowOwnerPid{tcp4Row("192.168.1.10", 50001, 3333)}
	searcher.fetchTCP4 = func() ([]winiphlpapi.MibTcpRowOwnerPid, error) {
		fetches++
		return table, nil
	}

	// Prime the empty snapshot, then let the connection appear.
	if _, err := searcher.findPid("tcp", netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 40000)); err == nil {
		t.Fatal("found a process for a port that is not in the table")
	}
	table = append(table, tcp4Row("192.168.1.10", 40000, 4444))

	pid, err := searcher.findPid("tcp", netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 40000))
	if err != nil {
		t.Fatalf("findPid after the connection appeared = %v", err)
	}
	if pid != 4444 {
		t.Fatalf("pid = %d, want 4444", pid)
	}
}

// Once the snapshot is older than tableTTL it is re-read even on a hit, so a
// recycled port cannot be answered from a stale table indefinitely.
func TestSnapshotExpires(t *testing.T) {
	fetches := 0
	searcher, now := newTestSearcher(&fetches, []winiphlpapi.MibTcpRowOwnerPid{
		tcp4Row("192.168.1.10", 50001, 1111),
	})
	source := netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 50001)

	if _, err := searcher.findPid("tcp", source); err != nil {
		t.Fatalf("first lookup = %v", err)
	}
	*now = now.Add(tableTTL / 2)
	if _, err := searcher.findPid("tcp", source); err != nil {
		t.Fatalf("lookup inside the ttl = %v", err)
	}
	if fetches != 1 {
		t.Fatalf("read the table %d times inside the ttl, want 1", fetches)
	}

	*now = now.Add(tableTTL * 2)
	if _, err := searcher.findPid("tcp", source); err != nil {
		t.Fatalf("lookup after the ttl = %v", err)
	}
	if fetches != 2 {
		t.Fatalf("read the table %d times, want 2 after the ttl expired", fetches)
	}
}

// The index must be built from the local address and port only: the caller's
// destination is not part of what the table can answer, and keying on it was
// exactly the bug that made every connection a full table walk.
// The helpers above encode what the tables actually contain; if that encoding is
// wrong every assertion below would pass against a table the searcher can never
// read, so check the round trip through the same decoders the searcher uses.
func TestTableEncodingMatchesTheDecoders(t *testing.T) {
	if got := winiphlpapi.DwordToAddr(dwordAddr("192.168.1.10")); got != netip.MustParseAddr("192.168.1.10") {
		t.Fatalf("address round trip = %v", got)
	}
	for _, port := range []uint16{1, 80, 443, 50001, 65535} {
		if got := winiphlpapi.DwordToPort(dwordPort(port)); got != port {
			t.Fatalf("port %d round trip = %d", port, got)
		}
	}
}

func TestIndexIgnoresDestination(t *testing.T) {
	index := indexTCP4([]winiphlpapi.MibTcpRowOwnerPid{tcp4Row("192.168.1.10", 50001, 1111)})
	pid, ok := index[netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 50001)]
	if !ok || pid != 1111 {
		t.Fatalf("index lookup = (%d, %v), want (1111, true)", pid, ok)
	}
}

func TestIndexDoesNotOverwriteRealPidWithIdlePid(t *testing.T) {
	index := indexTCP4([]winiphlpapi.MibTcpRowOwnerPid{
		tcp4Row("192.168.1.10", 50001, 1111),
		tcp4Row("192.168.1.10", 50001, 0),
	})
	pid, ok := index[netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 50001)]
	if !ok || pid != 1111 {
		t.Fatalf("index lookup = (%d, %v), want (1111, true)", pid, ok)
	}
}

func TestCachedIdlePidTriggersReload(t *testing.T) {
	fetches := 0
	searcher, _ := newTestSearcher(&fetches, nil)
	table := []winiphlpapi.MibTcpRowOwnerPid{
		tcp4Row("192.168.1.10", 50001, 0),
		tcp4Row("192.168.1.10", 50002, 2222),
	}
	searcher.fetchTCP4 = func() ([]winiphlpapi.MibTcpRowOwnerPid, error) {
		fetches++
		return table, nil
	}

	// Prime cache with port 50001 in TIME_WAIT (PID 0).
	if _, err := searcher.findPid("tcp", netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 50002)); err != nil {
		t.Fatalf("prime lookup = %v", err)
	}
	// Now port 50001 is reused by a live process inside the same tableTTL window.
	table[0] = tcp4Row("192.168.1.10", 50001, 5555)

	pid, err := searcher.findPid("tcp", netip.AddrPortFrom(netip.MustParseAddr("192.168.1.10"), 50001))
	if err != nil {
		t.Fatalf("findPid after port reuse = %v", err)
	}
	if pid != 5555 {
		t.Fatalf("pid = %d, want 5555", pid)
	}
	if fetches != 2 {
		t.Fatalf("read the table %d times, want 2", fetches)
	}
}

