package phantomcore

import (
	"strings"
	"sync"
	"testing"
)

const directConfig = `{"log":{"level":"warn"},"outbounds":[{"type":"direct","tag":"direct"}]}`

func TestCheckAcceptsMinimalConfig(t *testing.T) {
	if err := Check(directConfig, ""); err != nil {
		t.Fatalf("Check(minimal) = %v", err)
	}
}

func TestCheckRejectsGarbage(t *testing.T) {
	if err := Check(`{"outbounds":[{"type":"no-such-type","tag":"x"}]}`, ""); err == nil {
		t.Fatal("Check accepted an unknown outbound type")
	}
}

func TestCheckAcceptsPhantomSlot(t *testing.T) {
	cfg := `{"outbounds":[{"type":"direct","tag":"server@1"},{"type":"phantom-slot","tag":"proxy","target":"server@1"}]}`
	if err := Check(cfg, ""); err != nil {
		t.Fatalf("phantom-slot not registered: %v", err)
	}
}

type recordingSink struct {
	mu    sync.Mutex
	lines []string
}

func (s *recordingSink) Log(level int32, line string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.lines = append(s.lines, line)
}

func (s *recordingSink) joined() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	return strings.Join(s.lines, "\n")
}

func TestStartStopWithoutPlatform(t *testing.T) {
	cfg := `{"log":{"level":"info"},"inbounds":[{"type":"mixed","tag":"in","listen":"127.0.0.1","listen_port":0}],
	 "outbounds":[{"type":"direct","tag":"direct"}]}`
	sink := &recordingSink{}
	if err := Start(cfg, "", nil, sink); err != nil {
		t.Fatalf("Start = %v", err)
	}
	if err := Stop(); err != nil {
		t.Fatalf("Stop = %v", err)
	}
	if err := Stop(); err != nil {
		t.Fatalf("second Stop = %v", err)
	}
	logged := sink.joined()
	if !strings.Contains(logged, "sing-box started") {
		t.Fatalf("log sink got no start line:\n%s", logged)
	}
	if strings.Contains(logged, "\x1b[") {
		t.Fatalf("log sink got colour codes:\n%s", logged)
	}
	if strings.Contains(logged, "TRACE") || strings.Contains(logged, "DEBUG") {
		t.Fatalf("log sink got lines below the configured level:\n%s", logged)
	}
}

func TestStartRejectsBadXrayConfig(t *testing.T) {
	err := Start(directConfig, `{"outbounds":[{"protocol":"no-such-protocol"}]}`, nil, nil)
	if err == nil {
		_ = Stop()
		t.Fatal("Start accepted a broken xray config")
	}
}

func TestStartWithXray(t *testing.T) {
	xrayCfg := `{"log":{"loglevel":"none"},
	 "inbounds":[{"listen":"127.0.0.1","port":0,"protocol":"socks","settings":{"auth":"noauth"}}],
	 "outbounds":[{"protocol":"freedom"}]}`
	if err := Start(directConfig, xrayCfg, nil, nil); err != nil {
		t.Fatalf("Start with xray = %v", err)
	}
	if err := Stop(); err != nil {
		t.Fatal(err)
	}
}
