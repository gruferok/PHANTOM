// v2: hot swap — the phantom-slot outbound.
//
// A slot is a stable tag that points at one other outbound and can be moved to a
// different one while the instance runs. It exists because everything that reaches
// an outbound through `detour` (dns-remote, NTP, the links of a chain) resolves the
// tag exactly once, at start, and then holds the object
// (common/dialer/detour.go: DetourDialer.Dialer, initOnce). So the object under the
// tag `proxy` has to live for the whole session; only what it leads to may change.
//
// Behaviour is a one-member Selector: connections are wrapped in an interrupt.Group
// so a retarget can close them, and the type is an adapter.OutboundGroup so the
// router unwraps it to the real outbound in preMatchFlow.
//
// One thing the interrupt group does not reach, exactly as with Selector: a
// connection that arrived from an inbound. The router calls NewConnection on the
// slot, and from there the connection manager dials through the *target*, so the
// socket is never wrapped here. Only what the slot dials itself is — DNS through
// `detour`, url-test probes, the links of a chain above it. Cutting a replaced
// server's user traffic is therefore done where it can be done precisely, by
// closing the retired generation's connections through the traffic manager
// (closeGenerationConnections in server_swap.go).
//
// Two deliberate differences from Selector:
//   - Dependencies() is empty. Declaring the target a dependency would make
//     Manager.Remove(old target) fail with "is depended by proxy", which is exactly
//     the call that retires a generation. Start order stays safe anyway: the target
//     is resolved at StartStateStart, when every outbound of the config already
//     exists (the managers create them all before any start stage), and resolving
//     is a map lookup that dials nothing.
//   - Nothing is written to cache_file. Generation tags are single-use, and a
//     remembered selection would point at an outbound that no longer exists.
package slot

import (
	"context"
	"net"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/adapter/outbound"
	"github.com/sagernet/sing-box/common/interrupt"
	"github.com/sagernet/sing-box/common/urltest"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing/common"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/logger"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"
	"github.com/sagernet/sing/service"
)

// Type is the outbound type name used in the generated config.
const Type = "phantom-slot"

// Options is the JSON shape of a phantom-slot outbound:
//
//	{"type": "phantom-slot", "tag": "proxy", "target": "main@7"}
type Options struct {
	// Target is the tag this slot points at when the instance starts.
	Target string `json:"target,omitempty"`
	// InterruptExistConnections is the default for a Retarget that does not ask
	// for interruption explicitly; it mirrors the Selector option of the same name.
	InterruptExistConnections bool `json:"interrupt_exist_connections,omitempty"`
}

// Register publishes the type in an outbound registry. Called from
// boxmain.newBoxContext, so every box this core builds — the running instance and
// every test instance — understands it.
func Register(registry *outbound.Registry) {
	outbound.Register[Options](registry, Type, New)
}

var (
	_ adapter.Outbound                = (*Slot)(nil)
	_ adapter.OutboundGroup           = (*Slot)(nil)
	_ adapter.ConnectionHandler       = (*Slot)(nil)
	_ adapter.PacketConnectionHandler = (*Slot)(nil)
	_ adapter.Lifecycle               = (*Slot)(nil)
)

type Slot struct {
	outbound.Adapter
	ctx        context.Context
	outbound   adapter.OutboundManager
	connection adapter.ConnectionManager
	logger     logger.ContextLogger
	history    *urltest.HistoryStorage

	// current is the tag the slot points at and the object behind it, stored as
	// one value so a reader — the traffic tracker walking Now() while a dial goes
	// through the object — sees a pair that belongs together. The object is nil
	// until StartStateStart.
	current common.TypedValue[*target]

	interruptGroup               *interrupt.Group
	interruptExternalConnections bool
}

type target struct {
	tag      string
	outbound adapter.Outbound
}

func New(ctx context.Context, router adapter.Router, logger log.ContextLogger, tag string, options Options) (adapter.Outbound, error) {
	if options.Target == "" {
		return nil, E.New("missing target")
	}
	if options.Target == tag {
		return nil, E.New("target points at the slot itself: ", tag)
	}
	slot := &Slot{
		// No dependencies and no network restriction: Network() follows the target.
		Adapter:                      outbound.NewAdapter(Type, tag, nil, nil),
		ctx:                          ctx,
		outbound:                     service.FromContext[adapter.OutboundManager](ctx),
		connection:                   service.FromContext[adapter.ConnectionManager](ctx),
		logger:                       logger,
		history:                      service.PtrFromContext[urltest.HistoryStorage](ctx),
		interruptGroup:               interrupt.NewGroup(),
		interruptExternalConnections: options.InterruptExistConnections,
	}
	slot.current.Store(&target{tag: options.Target})
	return slot, nil
}

// Start resolves the target at StartStateStart. Every outbound of the config
// exists by then — the managers create them all before any start stage — so a
// slot may point at any of them regardless of the order they appear in, and
// resolving is a map lookup that dials nothing. It is done this early, rather
// than at StartStatePostStart as the design first said, because the inbounds
// start accepting at StartStateStart and a connection arriving before PostStart
// would otherwise be refused with "has no target yet".
func (s *Slot) Start(stage adapter.StartStage) error {
	if stage != adapter.StartStateStart {
		return nil
	}
	tag := s.current.Load().tag
	detour, loaded := s.outbound.Outbound(tag)
	if !loaded {
		return E.New("target outbound not found: ", tag)
	}
	s.current.Store(&target{tag: tag, outbound: detour})
	return nil
}

// Close owns nothing: the target belongs to the outbound manager, and the
// connections wrapped in the interrupt group are closed by whoever opened them.
func (s *Slot) Close() error {
	return nil
}

// Retarget moves the slot onto another outbound. interruptExisting closes the
// slot's external connections as well as its internal ones (DNS, probes); false
// still closes the internal ones, as Selector does.
func (s *Slot) Retarget(tag string, interruptExisting bool) error {
	if tag == "" {
		return E.New("phantom-slot[", s.Tag(), "]: empty target")
	}
	if tag == s.Tag() {
		return E.New("phantom-slot[", s.Tag(), "]: target points at the slot itself")
	}
	detour, loaded := s.outbound.Outbound(tag)
	if !loaded {
		return E.New("phantom-slot[", s.Tag(), "]: target outbound not found: ", tag)
	}
	s.current.Store(&target{tag: tag, outbound: detour})
	s.logger.Info("phantom-slot[", s.Tag(), "] retargeted to ", tag)
	s.interruptGroup.Interrupt(interruptExisting)
	if s.history != nil {
		s.history.NotifyUpdated()
	}
	return nil
}

// InterruptExistConnections reports the default the config asked for, so the
// caller can fall back to it when a request says nothing.
func (s *Slot) InterruptExistConnections() bool {
	return s.interruptExternalConnections
}

func (s *Slot) Now() string {
	return s.current.Load().tag
}

func (s *Slot) All() []string {
	return []string{s.current.Load().tag}
}

func (s *Slot) Network() []string {
	selected := s.current.Load().outbound
	if selected == nil {
		return []string{N.NetworkTCP, N.NetworkUDP}
	}
	return selected.Network()
}

func (s *Slot) notStarted() error {
	return E.New("phantom-slot[", s.Tag(), "] has no target yet")
}

func (s *Slot) DialContext(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	selected := s.current.Load().outbound
	if selected == nil {
		return nil, s.notStarted()
	}
	conn, err := selected.DialContext(ctx, network, destination)
	if err != nil {
		return nil, err
	}
	return s.interruptGroup.NewConn(conn, interrupt.IsExternalConnectionFromContext(ctx)), nil
}

func (s *Slot) ListenPacket(ctx context.Context, destination M.Socksaddr) (net.PacketConn, error) {
	selected := s.current.Load().outbound
	if selected == nil {
		return nil, s.notStarted()
	}
	conn, err := selected.ListenPacket(ctx, destination)
	if err != nil {
		return nil, err
	}
	return s.interruptGroup.NewPacketConn(conn, interrupt.IsExternalConnectionFromContext(ctx)), nil
}

func (s *Slot) NewConnection(ctx context.Context, conn net.Conn, metadata adapter.InboundContext, onClose N.CloseHandlerFunc) {
	ctx = interrupt.ContextWithIsExternalConnection(ctx)
	selected := s.current.Load().outbound
	if selected == nil {
		err := s.notStarted()
		s.logger.ErrorContext(ctx, err)
		N.CloseOnHandshakeFailure(conn, onClose, err) //nolint:errcheck — the error is already logged
		return
	}
	if outboundHandler, isHandler := selected.(adapter.ConnectionHandler); isHandler {
		outboundHandler.NewConnection(ctx, conn, metadata, onClose)
	} else {
		s.connection.NewConnection(ctx, selected, conn, metadata, onClose)
	}
}

func (s *Slot) NewPacketConnection(ctx context.Context, conn N.PacketConn, metadata adapter.InboundContext, onClose N.CloseHandlerFunc) {
	ctx = interrupt.ContextWithIsExternalConnection(ctx)
	selected := s.current.Load().outbound
	if selected == nil {
		err := s.notStarted()
		s.logger.ErrorContext(ctx, err)
		N.CloseOnHandshakeFailure(conn, onClose, err) //nolint:errcheck — the error is already logged
		return
	}
	if outboundHandler, isHandler := selected.(adapter.PacketConnectionHandler); isHandler {
		outboundHandler.NewPacketConnection(ctx, conn, metadata, onClose)
	} else {
		s.connection.NewPacketConnection(ctx, selected, conn, metadata, onClose)
	}
}
