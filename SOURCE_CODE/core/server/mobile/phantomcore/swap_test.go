package phantomcore

import (
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"testing"
)

func freePort(t *testing.T) int {
	l, _ := net.Listen("tcp", "127.0.0.1:0")
	defer l.Close()
	return l.Addr().(*net.TCPAddr).Port
}

func TestSwapRetargetsProxySlot(t *testing.T) {
	cfg := fmt.Sprintf(`{"inbounds":[{"type":"mixed","tag":"in","listen":"127.0.0.1","listen_port":%d}],
	 "outbounds":[{"type":"direct","tag":"server@1"},{"type":"phantom-slot","tag":"proxy","target":"server@1"}],
	 "route":{"final":"proxy"}}`, freePort(t))
	if err := Start(cfg, "", nil, nil); err != nil {
		t.Fatal(err)
	}
	defer Stop()
	if err := SwapOutbound(`{"outbound":{"type":"block","tag":"x"}}`, true); err != nil {
		t.Fatalf("swap: %v", err)
	}
	if got := currentSlotTarget(); got != "server@2" {
		t.Fatalf("slot target = %q, want server@2", got)
	}
}

func TestSwapWithoutSlotFails(t *testing.T) {
	cfg := `{"outbounds":[{"type":"direct","tag":"direct"}]}`
	if err := Start(cfg, "", nil, nil); err != nil {
		t.Fatal(err)
	}
	defer Stop()
	if err := SwapOutbound(`{"outbound":{"type":"direct","tag":"x"}}`, true); err == nil {
		t.Fatal("swap must fail when there is no phantom-slot")
	}
}

func hasOutbound(tag string) bool {
	stateMu.Lock()
	defer stateMu.Unlock()
	if running == nil {
		return false
	}
	_, found := running.box.Outbound().Outbound(tag)
	return found
}

func TestSwapRetiresPreviousGeneration(t *testing.T) {
	cfg := `{"outbounds":[{"type":"direct","tag":"server@1"},{"type":"phantom-slot","tag":"proxy","target":"server@1"}]}`
	if err := Start(cfg, "", nil, nil); err != nil {
		t.Fatal(err)
	}
	defer Stop()
	// Without interrupt the old generation drains first: it is still there.
	if err := SwapOutbound(`{"outbound":{"type":"direct","tag":"x"}}`, false); err != nil {
		t.Fatalf("swap: %v", err)
	}
	if !hasOutbound("server@1") || !hasOutbound("server@2") {
		t.Fatal("a swap without interrupt must keep server@1 for the drain")
	}
	// With interrupt it goes at once.
	if err := SwapOutbound(`{"outbound":{"type":"direct","tag":"x"}}`, true); err != nil {
		t.Fatalf("swap: %v", err)
	}
	if hasOutbound("server@2") || !hasOutbound("server@3") {
		t.Fatal("an interrupting swap must remove server@2 at once")
	}
	if got := currentSlotTarget(); got != "server@3" {
		t.Fatalf("slot target = %q, want server@3", got)
	}
}

func TestSwapWithXrayMovesOntoNewInstance(t *testing.T) {
	xray := func() string {
		return `{"log":{"loglevel":"none"},
		 "inbounds":[{"listen":"127.0.0.1","port":10808,"protocol":"socks","settings":{"auth":"noauth"}}],
		 "outbounds":[{"protocol":"freedom"}]}`
	}
	cfg := `{"outbounds":[{"type":"direct","tag":"server@1"},{"type":"phantom-slot","tag":"proxy","target":"server@1"}]}`
	if err := Start(cfg, "", nil, nil); err != nil {
		t.Fatal(err)
	}
	defer Stop()
	probe := `{"outbound":{"type":"socks","tag":"x","server":"127.0.0.1","server_port":10808,"version":"5"},"xray":` + xray() + `}`
	for range 2 {
		// Both generations name port 10808; each must get its own.
		if err := SwapOutbound(probe, false); err != nil {
			t.Fatalf("swap: %v", err)
		}
	}
	if got := currentSlotTarget(); got != "server@3" {
		t.Fatalf("slot target = %q, want server@3", got)
	}
}

func TestQueryStats(t *testing.T) {
	if got := QueryStats(); got != `{"up":0,"down":0,"connections":0}` {
		t.Fatalf("stats with nothing running = %s", got)
	}
	port := freePort(t)
	cfg := fmt.Sprintf(`{"inbounds":[{"type":"mixed","tag":"in","listen":"127.0.0.1","listen_port":%d}],
	 "outbounds":[{"type":"direct","tag":"direct"}]}`, port)
	if err := Start(cfg, "", nil, nil); err != nil {
		t.Fatal(err)
	}
	defer Stop()
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		_, _ = w.Write([]byte(strings.Repeat("x", 4096)))
	}))
	defer srv.Close()
	proxy, _ := url.Parse(fmt.Sprintf("http://127.0.0.1:%d", port))
	client := &http.Client{Transport: &http.Transport{Proxy: http.ProxyURL(proxy), DisableKeepAlives: true}}
	resp, err := client.Get(srv.URL)
	if err != nil {
		t.Fatal(err)
	}
	_, _ = io.Copy(io.Discard, resp.Body)
	_ = resp.Body.Close()
	var stats struct {
		Up, Down    int64
		Connections int32
	}
	if err = json.Unmarshal([]byte(QueryStats()), &stats); err != nil {
		t.Fatal(err)
	}
	if stats.Up <= 0 || stats.Down < 4096 {
		t.Fatalf("traffic through the core not counted: %+v", stats)
	}
}

func TestSwapToUnknownTypeKeepsSlot(t *testing.T) {
	cfg := `{"outbounds":[{"type":"direct","tag":"server@1"},{"type":"phantom-slot","tag":"proxy","target":"server@1"}]}`
	if err := Start(cfg, "", nil, nil); err != nil {
		t.Fatal(err)
	}
	defer Stop()
	if err := SwapOutbound(`{"outbound":{"type":"no-such","tag":"x"}}`, true); err == nil {
		t.Fatal("swap to an unknown outbound type must fail")
	}
	if got := currentSlotTarget(); got != "server@1" {
		t.Fatalf("slot target = %q after a failed swap, want server@1", got)
	}
	if hasOutbound("server@2") {
		t.Fatal("a failed swap left server@2 behind")
	}
}
