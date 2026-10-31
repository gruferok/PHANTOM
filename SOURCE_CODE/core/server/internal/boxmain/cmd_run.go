package boxmain

import (
	"ThroneCore/internal/boxbox"
	"context"
	"fmt"
	"os"
	"os/signal"
	runtimeDebug "runtime/debug"
	"syscall"
	"time"

	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/json"
	"github.com/spf13/cobra"
)

// Fatalf is how this package leaves when a start or a close will not unwind:
// closeMonitor reaches it when instance.Start() has not returned FatalStopTimeout
// after the signal that asked it to stop. It is a variable because the policy
// belongs to whoever owns the process - main.go points it at emergencyExit,
// which tries the teardown and still exits on a deadline - while the CLI
// product, which has no teardown to run, keeps the plain log.Fatalf.
//
// Note that this is a real exit path, not a theoretical one: Create() is what
// server.go:390/506 call, and by the time Start() hangs the box may already
// hold a half-open TUN or a DNS hook. That is the case this hook exists for
// (rev/4_V6.md V2-119).
var Fatalf = func(msg string) {
	log.Fatal(msg)
}

var commandRun = &cobra.Command{
	Use:   "run",
	Short: "Run service",
	Run: func(cmd *cobra.Command, args []string) {
		err := run()
		if err != nil {
			log.Fatal(err)
		}
	},
}

func init() {
	mainCommand.AddCommand(commandRun)
}

type OptionsEntry struct {
	content []byte
	path    string
	options option.Options
}

func parseConfig(ctx context.Context, configContent []byte) (*option.Options, error) {
	var (
		err error
	)
	options, err := json.UnmarshalExtendedContext[option.Options](ctx, configContent)
	if err != nil {
		return nil, E.Cause(err, "decode config at ", string(configContent))
	}
	return &options, nil
}

func Create(configContent []byte) (*boxbox.Box, context.CancelFunc, error) {
	// Build a fresh, independent context per call. Concurrent Create calls (e.g.
	// several parallel URL tests) must not share one service.Registry, or their
	// boxes clobber each other's OutboundManager and BatchURLTest panics with
	// "no outbound with tag ... found". See newBoxContext.
	ctx := newBoxContext()
	options, err := parseConfig(ctx, configContent)
	if err != nil {
		return nil, nil, err
	}
	if disableColor {
		if options.Log == nil {
			options.Log = &option.LogOptions{}
		}
		options.Log.DisableColor = true
	}
	ctx, cancel := context.WithCancel(ctx)
	instance, err := boxbox.New(boxbox.Options{
		Context: ctx,
		Options: *options,
	})
	if err != nil {
		cancel()
		return nil, nil, E.Cause(err, "create service")
	}

	osSignals := make(chan os.Signal, 1)
	signal.Notify(osSignals, os.Interrupt, syscall.SIGTERM, syscall.SIGHUP)
	defer func() {
		signal.Stop(osSignals)
		close(osSignals)
	}()
	startCtx, finishStart := context.WithCancel(context.Background())
	go func() {
		_, loaded := <-osSignals
		if loaded {
			cancel()
			closeMonitor(startCtx)
		}
	}()
	err = instance.Start()
	finishStart()
	if err != nil {
		cancel()
		return nil, nil, E.Cause(err, "start service")
	}
	return instance, cancel, nil
}

func run() error {
	osSignals := make(chan os.Signal, 1)
	signal.Notify(osSignals, os.Interrupt, syscall.SIGTERM)
	defer signal.Stop(osSignals)
	for {
		instance, cancel, err := Create([]byte{})
		if err != nil {
			return err
		}
		runtimeDebug.FreeOSMemory()
		for {
			osSignal := <-osSignals
			cancel()
			closeCtx, closed := context.WithCancel(context.Background())
			go closeMonitor(closeCtx)
			err = instance.Close()
			closed()
			if osSignal != syscall.SIGHUP {
				if err != nil {
					log.Error(E.Cause(err, "sing-box did not closed properly"))
				}
				return nil
			}
			break
		}
	}
}

func closeMonitor(ctx context.Context) {
	time.Sleep(C.FatalStopTimeout)
	select {
	case <-ctx.Done():
		return
	default:
	}
	Fatalf(fmt.Sprintf("sing-box did not close after %s, abandoning a start that will not unwind", C.FatalStopTimeout))
}
