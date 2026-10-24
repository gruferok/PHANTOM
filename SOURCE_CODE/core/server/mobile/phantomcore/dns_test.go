package phantomcore

import (
	"context"
	"net/netip"
	"testing"

	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"

	mDNS "github.com/miekg/dns"
)

// fakeLocalDNS answers every Lookup with one address, as the app's transport does on
// Android < 10 (Raw false).
type fakeLocalDNS struct {
	answer  string
	lookups []string
}

func (f *fakeLocalDNS) Raw() bool { return false }

func (f *fakeLocalDNS) Lookup(ctx *ExchangeContext, network string, domain string) error {
	f.lookups = append(f.lookups, network+" "+domain)
	ctx.Success(f.answer)
	return nil
}

func (f *fakeLocalDNS) Exchange(ctx *ExchangeContext, message []byte) error {
	panic("Exchange with Raw false")
}

func createLocal(t *testing.T) (*mDNS.Msg, error) {
	t.Helper()
	registry := include.DNSTransportRegistry()
	registerLocalDNS(registry)
	ctx := context.Background()
	transport, err := registry.CreateDNSTransport(ctx, log.NewNOPFactory().NewLogger("dns"), "dns-direct", C.DNSTypeLocal, &option.LocalDNSServerOptions{})
	if err != nil {
		t.Fatal(err)
	}
	query := new(mDNS.Msg)
	query.SetQuestion("fi1.example.com.", mDNS.TypeA)
	return transport.Exchange(ctx, query)
}

// Regression: on Android `local` read the missing /etc/resolv.conf and asked localhost:53, so no
// server domain resolved and the VPN passed no traffic at all.
func TestLocalDNSGoesThroughTheAppTransport(t *testing.T) {
	fake := &fakeLocalDNS{answer: "203.0.113.7"}
	SetLocalDNSTransport(fake)
	defer SetLocalDNSTransport(nil)

	response, err := createLocal(t)
	if err != nil {
		t.Fatal(err)
	}
	if len(fake.lookups) != 1 || fake.lookups[0] != "ip4 fi1.example.com." {
		t.Fatalf("lookups = %v", fake.lookups)
	}
	if len(response.Answer) != 1 {
		t.Fatalf("answer = %v", response.Answer)
	}
	got, _ := netip.AddrFromSlice(response.Answer[0].(*mDNS.A).A)
	if got.Unmap() != netip.MustParseAddr("203.0.113.7") {
		t.Fatalf("address = %v", got)
	}
}
