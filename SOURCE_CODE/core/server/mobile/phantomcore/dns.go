package phantomcore

// The `local` DNS server through the app, from libbox (experimental/libbox/dns.go and the
// registration in config.go baseContext). sing-box's own `local` transport reads
// /etc/resolv.conf, which Android does not have: it then falls back to localhost:53, nothing
// answers there, and no server domain resolves — every connection fails before it starts. With a
// transport set here, `local` asks Android's resolver instead, in every box: the session's and
// the probes' (ping, speed, checks), which may run while no session does.

import (
	"context"
	"net/netip"
	"strings"
	"sync"
	"syscall"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/dns"
	"github.com/sagernet/sing-box/dns/transport/local"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	"github.com/sagernet/sing/common"
	E "github.com/sagernet/sing/common/exceptions"
	M "github.com/sagernet/sing/common/metadata"
	"github.com/sagernet/sing/service"

	mDNS "github.com/miekg/dns"
)

// LocalDNSTransport is implemented by the app. Raw() true: Exchange gets the whole DNS message
// (DnsResolver.rawQuery, Android 10+); false: Lookup gets only A/AAAA questions and answers with
// Success (InetAddress.getAllByName on older Android).
type LocalDNSTransport interface {
	Raw() bool
	Lookup(ctx *ExchangeContext, network string, domain string) error
	Exchange(ctx *ExchangeContext, message []byte) error
}

var (
	localDNSAccess sync.RWMutex
	localDNS       LocalDNSTransport
)

// SetLocalDNSTransport makes every box built from now on resolve `local` through transport; nil
// goes back to sing-box's own. The app calls it once at startup, before any Start or probe.
func SetLocalDNSTransport(transport LocalDNSTransport) {
	localDNSAccess.Lock()
	localDNS = transport
	localDNSAccess.Unlock()
}

func currentLocalDNS() LocalDNSTransport {
	localDNSAccess.RLock()
	defer localDNSAccess.RUnlock()
	return localDNS
}

// registerLocalDNS replaces the `local` type in registry when the app gave a transport.
func registerLocalDNS(registry *dns.TransportRegistry) {
	transport := currentLocalDNS()
	if transport == nil {
		return
	}
	dns.RegisterTransport[option.LocalDNSServerOptions](registry, C.DNSTypeLocal, func(ctx context.Context, logger log.ContextLogger, tag string, options option.LocalDNSServerOptions) (adapter.DNSTransport, error) {
		return newPlatformDNSTransport(ctx, logger, transport, tag, options)
	})
}

type platformDNSTransport struct {
	dns.TransportAdapter
	iif               LocalDNSTransport
	preferredResolver *local.PreferredDomainResolver
	networkManager    adapter.NetworkManager
}

func newPlatformDNSTransport(ctx context.Context, logger log.ContextLogger, iif LocalDNSTransport, tag string, options option.LocalDNSServerOptions) (*platformDNSTransport, error) {
	preferredResolver, err := local.NewPreferredDomainResolver(ctx, logger, options)
	if err != nil {
		return nil, err
	}
	return &platformDNSTransport{
		TransportAdapter:  dns.NewTransportAdapterWithLocalOptions(C.DNSTypeLocal, tag, options),
		iif:               iif,
		preferredResolver: preferredResolver,
		networkManager:    service.FromContext[adapter.NetworkManager](ctx),
	}, nil
}

func (p *platformDNSTransport) Start(stage adapter.StartStage) error {
	p.preferredResolver.Start(stage)
	return nil
}

func (p *platformDNSTransport) Close() error {
	return nil
}

func (p *platformDNSTransport) Reset() {
}

func (p *platformDNSTransport) PreferredDomain(domain string) bool {
	return p.preferredResolver.PreferredDomain(domain)
}

func (p *platformDNSTransport) Environment() []string {
	if p.networkManager == nil {
		return nil
	}
	defaultInterface := p.networkManager.DefaultNetworkInterface()
	if defaultInterface == nil {
		return nil
	}
	return defaultInterface.DNSServers
}

func (p *platformDNSTransport) Exchange(ctx context.Context, message *mDNS.Msg) (*mDNS.Msg, error) {
	if localResponse := p.preferredResolver.Lookup(message); localResponse != nil {
		return localResponse, nil
	}
	response := &ExchangeContext{context: ctx}
	if p.iif.Raw() {
		messageBytes, err := message.Pack()
		if err != nil {
			return nil, err
		}
		done := make(chan error, 1)
		go func() {
			exchangeErr := p.iif.Exchange(response, messageBytes)
			if exchangeErr == nil {
				exchangeErr = response.error
			}
			done <- exchangeErr
		}()
		select {
		case err = <-done:
			if err != nil {
				return nil, err
			}
			return &response.message, nil
		case <-ctx.Done():
			return nil, ctx.Err()
		}
	}
	question := message.Question[0]
	var network string
	switch question.Qtype {
	case mDNS.TypeA:
		network = "ip4"
	case mDNS.TypeAAAA:
		network = "ip6"
	default:
		return nil, E.New("only IP queries are supported by this Android version")
	}
	done := make(chan error, 1)
	go func() {
		lookupErr := p.iif.Lookup(response, network, question.Name)
		if lookupErr == nil {
			lookupErr = response.error
		}
		done <- lookupErr
	}()
	select {
	case err := <-done:
		if err != nil {
			return nil, err
		}
		return dns.FixedResponse(message.Id, question, response.addresses, C.DefaultDNSTTL), nil
	case <-ctx.Done():
		return nil, ctx.Err()
	}
}

func (p *platformDNSTransport) ExchangeAsync(ctx context.Context, message *mDNS.Msg, callback func(response *mDNS.Msg, err error)) {
	go func() {
		callback(p.Exchange(ctx, message))
	}()
}

// Func is a callback the app hands in: OnCancel's.
type Func interface {
	Invoke() error
}

// ExchangeContext carries one query to the app and its answer back.
type ExchangeContext struct {
	context   context.Context
	message   mDNS.Msg
	addresses []netip.Addr
	error     error
}

// OnCancel runs callback once the query is abandoned (timeout, box closing).
func (c *ExchangeContext) OnCancel(callback Func) {
	go func() {
		<-c.context.Done()
		_ = callback.Invoke()
	}()
}

// Success takes the answer of a Lookup: addresses, one per line.
func (c *ExchangeContext) Success(result string) {
	c.addresses = common.Map(common.Filter(strings.Split(result, "\n"), func(it string) bool {
		return !common.IsEmpty(it)
	}), func(it string) netip.Addr {
		return M.ParseSocksaddrHostPort(it, 0).Unwrap().Addr
	})
}

// RawSuccess takes the answer of an Exchange: the whole DNS message.
func (c *ExchangeContext) RawSuccess(result []byte) {
	if err := c.message.Unpack(result); err != nil {
		c.error = E.Cause(err, "parse response")
	}
}

// ErrorCode reports a DNS rcode (3 = NXDOMAIN).
func (c *ExchangeContext) ErrorCode(code int32) {
	c.error = dns.RcodeError(code)
}

// ErrnoCode reports a system errno.
func (c *ExchangeContext) ErrnoCode(code int32) {
	c.error = syscall.Errno(code)
}

var (
	_ adapter.DNSTransport                    = (*platformDNSTransport)(nil)
	_ adapter.DNSTransportWithPreferredDomain = (*platformDNSTransport)(nil)
	_ adapter.DNSTransportWithEnvironment     = (*platformDNSTransport)(nil)
)
