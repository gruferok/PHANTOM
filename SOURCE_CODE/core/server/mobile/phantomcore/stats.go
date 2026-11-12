package phantomcore

import (
	"encoding/json"

	"ThroneCore/internal/boxbox"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/common/trafficcontrol"
	"github.com/sagernet/sing/service"
)

type statsResponse struct {
	Up          int64 `json:"up"`
	Down        int64 `json:"down"`
	Connections int32 `json:"connections"`
}

// QueryStats returns {"up","down","connections"}: bytes through the core since
// Start and the connections open now. All zero when nothing runs.
func QueryStats() (out string) {
	defer func() {
		if recover() != nil {
			out = `{"up":0,"down":0,"connections":0}`
		}
	}()
	var stats statsResponse
	stateMu.Lock()
	current := running
	stateMu.Unlock()
	if current != nil {
		// The same manager the desktop's QueryStats reads (server.go).
		if manager := service.PtrFromContext[trafficcontrol.Manager](current.box.Context()); manager != nil {
			stats.Up, stats.Down = manager.Total()
			stats.Connections = int32(manager.ConnectionsLen())
		}
	}
	encoded, _ := json.Marshal(stats)
	return string(encoded)
}

// ensureTrafficManager gives the box the traffic manager QueryStats reads.
// boxbox.New creates one only with the Clash API on; turning that on just for
// the counters would need the with_clash_api tag in every build, tests included.
// So when the config has none, one is added here the way box.New adds its own:
// registered in the context, appended to the router's trackers, started. The
// caller closes it after the box (closeTrafficManager). Returns nil when the
// config's own is in place.
func ensureTrafficManager(box *boxbox.Box) *trafficcontrol.Manager {
	if service.PtrFromContext[trafficcontrol.Manager](box.Context()) != nil {
		return nil
	}
	manager := trafficcontrol.NewManager(box.Outbound())
	service.MustRegisterPtr(box.Context(), manager)
	box.Router().AppendTracker(manager)
	_ = manager.Start(adapter.StartStateInitialize)
	return manager
}

func closeTrafficManager(manager *trafficcontrol.Manager) {
	if manager != nil {
		_ = manager.Close()
	}
}
