package phantomcore

import (
	"context"

	"ThroneCore/internal/boxbox"
	"ThroneCore/internal/slot"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/adapter/outbound"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/json"
	"github.com/sagernet/sing/service"
)

// newBoxContext builds a fresh context for one box, as libbox baseContext does,
// with the outbound registry that knows phantom-slot. Every box gets its own:
// boxbox.New registers its managers in the context's registry, and two boxes
// sharing one would overwrite each other's (see boxmain.newBoxContext).
// platform may be nil — then sing-box runs as on a desktop, which only the Go
// tests do.
func newBoxContext(platform adapter.PlatformInterface) context.Context {
	dnsRegistry := include.DNSTransportRegistry()
	registerLocalDNS(dnsRegistry)
	ctx := boxbox.Context(context.Background(),
		include.InboundRegistry(),
		outboundRegistry(),
		include.EndpointRegistry(),
		dnsRegistry,
		include.ServiceRegistry(),
		include.CertificateProviderRegistry(),
	)
	if platform != nil {
		ctx = service.ContextWith[adapter.PlatformInterface](ctx, platform)
	}
	return ctx
}

func outboundRegistry() *outbound.Registry {
	registry := include.OutboundRegistry()
	slot.Register(registry)
	return registry
}

func parseOptions(ctx context.Context, configJson string) (option.Options, error) {
	options, err := json.UnmarshalExtendedContext[option.Options](ctx, []byte(configJson))
	if err != nil {
		return option.Options{}, E.Cause(err, "decode config")
	}
	return options, nil
}
