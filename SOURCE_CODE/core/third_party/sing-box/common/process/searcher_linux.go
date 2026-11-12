//go:build linux

package process

import (
	"context"
	"errors"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"time"
	"unicode"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/contrab/freelru"
	"github.com/sagernet/sing/contrab/maphash"
)

const pathProc = "/proc"

var _ Searcher = (*linuxSearcher)(nil)

type linuxSearcher struct {
	logger               log.ContextLogger
	packageManager       tun.PackageManager
	diagConns            [4]*socketDiagConn
	processPathCache     *freelru.Cache[processPathKey, string]
	processPathMissCache *freelru.Cache[processPathKey, error]
	processScanMutex     sync.Mutex
}

type processPathKey struct {
	inode uint32
	uid   uint32
}

func NewSearcher(config Config) (Searcher, error) {
	processPathCache := common.Must1(freelru.New[processPathKey, string](4096, maphash.NewHasher[processPathKey]().Hash32, true))
	// An inode belongs to the same socket for its whole lifetime. Caching the
	// resolved path avoids another /proc walk for later lookups of that socket.
	processPathCache.SetLifetime(5 * time.Minute)
	processPathMissCache := common.Must1(freelru.New[processPathKey, error](1024, maphash.NewHasher[processPathKey]().Hash32, true))
	// Negative results are intentionally short-lived: a procfs race may resolve
	// on the next connection, but a dead socket must not trigger a scan storm.
	processPathMissCache.SetLifetime(250 * time.Millisecond)
	searcher := &linuxSearcher{
		logger:               config.Logger,
		packageManager:       config.PackageManager,
		processPathCache:     processPathCache,
		processPathMissCache: processPathMissCache,
	}
	for _, family := range []uint8{syscall.AF_INET, syscall.AF_INET6} {
		for _, protocol := range []uint8{syscall.IPPROTO_TCP, syscall.IPPROTO_UDP} {
			searcher.diagConns[socketDiagConnIndex(family, protocol)] = &socketDiagConn{
				family:   family,
				protocol: protocol,
				fd:       -1,
			}
		}
	}
	return searcher, nil
}

func (s *linuxSearcher) ResetCache() {
	s.processPathCache.Purge()
	s.processPathMissCache.Purge()
}

func (s *linuxSearcher) Close() error {
	var errs []error
	for _, conn := range s.diagConns {
		if conn == nil {
			continue
		}
		errs = append(errs, conn.Close())
	}
	return E.Errors(errs...)
}

func (s *linuxSearcher) FindProcessInfo(ctx context.Context, network string, source netip.AddrPort, destination netip.AddrPort) (*adapter.ConnectionOwner, error) {
	inode, uid, err := s.resolveSocketByNetlink(network, source, destination)
	if err != nil {
		return nil, err
	}
	processInfo := &adapter.ConnectionOwner{
		UserId: int32(uid),
	}
	processPath, err := s.findProcessPath(inode, uid)
	if err != nil {
		s.logger.DebugContext(ctx, "find process path: ", err)
	} else {
		processInfo.ProcessPath = processPath
	}
	if s.packageManager != nil {
		appID := uid % 100000
		var packageNames []string
		if sharedPackage, loaded := s.packageManager.SharedPackageByID(appID); loaded {
			packageNames = append(packageNames, sharedPackage)
		}
		if packages, loaded := s.packageManager.PackagesByID(appID); loaded {
			packageNames = append(packageNames, packages...)
		}
		processInfo.AndroidPackageNames = common.Uniq(packageNames)
	}
	return processInfo, nil
}

func (s *linuxSearcher) resolveSocketByNetlink(network string, source netip.AddrPort, destination netip.AddrPort) (inode, uid uint32, err error) {
	family, protocol, err := socketDiagSettings(network, source)
	if err != nil {
		return 0, 0, err
	}
	conn := s.diagConns[socketDiagConnIndex(family, protocol)]
	if conn == nil {
		return 0, 0, E.New("missing socket diag connection for family=", family, " protocol=", protocol)
	}
	if destination.IsValid() && source.Addr().BitLen() == destination.Addr().BitLen() {
		inode, uid, err = conn.query(source, destination)
		if err == nil {
			return inode, uid, nil
		}
		if !errors.Is(err, ErrNotFound) {
			return 0, 0, err
		}
	}
	return querySocketDiagOnce(family, protocol, source)
}

func (s *linuxSearcher) findProcessPath(targetInode, uid uint32) (string, error) {
	key := processPathKey{inode: targetInode, uid: uid}
	if processPath, loaded := s.processPathCache.Get(key); loaded {
		return processPath, nil
	}
	if cachedErr, loaded := s.processPathMissCache.Get(key); loaded {
		return "", cachedErr
	}

	// A burst of new connections used to walk all of /proc concurrently. Keep
	// the scan serialized and check both caches again after waiting: another
	// lookup may already have resolved this socket.
	s.processScanMutex.Lock()
	defer s.processScanMutex.Unlock()
	if processPath, loaded := s.processPathCache.Get(key); loaded {
		return processPath, nil
	}
	if cachedErr, loaded := s.processPathMissCache.Get(key); loaded {
		return "", cachedErr
	}

	processPath, err := findProcessPathByInode(pathProc, targetInode, uid)
	if err != nil {
		if errors.Is(err, ErrNotFound) {
			s.processPathMissCache.Add(key, err)
		}
		return "", err
	}
	s.processPathCache.Add(key, processPath)
	return processPath, nil
}

// findProcessPathByInode looks only for the requested socket and stops as soon
// as it is found. The previous implementation built a complete inode map and
// resolved every process executable before checking whether the target was
// present; a new connection invalidated that map and repeated all of the work.
func findProcessPathByInode(procRoot string, targetInode, uid uint32) (string, error) {
	files, err := os.ReadDir(procRoot)
	if err != nil {
		return "", err
	}
	buffer := make([]byte, syscall.PathMax)
	for _, file := range files {
		if !file.IsDir() || !isPid(file.Name()) {
			continue
		}
		info, err := file.Info()
		if err != nil {
			if isIgnorableProcError(err) {
				continue
			}
			return "", err
		}
		if info.Sys().(*syscall.Stat_t).Uid != uid {
			continue
		}
		processPath := filepath.Join(procRoot, file.Name())
		fdPath := filepath.Join(processPath, "fd")
		fds, err := os.ReadDir(fdPath)
		if err != nil {
			continue
		}
		for _, fd := range fds {
			n, err := syscall.Readlink(filepath.Join(fdPath, fd.Name()), buffer)
			if err != nil {
				continue
			}
			inode, ok := parseSocketInode(buffer[:n])
			if !ok || inode != targetInode {
				continue
			}
			// Resolving exe is only necessary for the matching process, not for
			// every process owned by this UID.
			exePath, err := os.Readlink(filepath.Join(processPath, "exe"))
			if err != nil {
				return "", err
			}
			return exePath, nil
		}
	}
	return "", E.Cause(ErrNotFound, "process of uid(", uid, "), inode(", targetInode, ") not found")
}

func isIgnorableProcError(err error) bool {
	return os.IsNotExist(err) || os.IsPermission(err)
}

func parseSocketInode(link []byte) (uint32, bool) {
	const socketPrefix = "socket:["
	if len(link) <= len(socketPrefix) || string(link[:len(socketPrefix)]) != socketPrefix || link[len(link)-1] != ']' {
		return 0, false
	}
	var inode uint64
	for _, char := range link[len(socketPrefix) : len(link)-1] {
		if char < '0' || char > '9' {
			return 0, false
		}
		inode = inode*10 + uint64(char-'0')
		if inode > uint64(^uint32(0)) {
			return 0, false
		}
	}
	return uint32(inode), true
}

func isPid(s string) bool {
	return strings.IndexFunc(s, func(r rune) bool {
		return !unicode.IsDigit(r)
	}) == -1
}
