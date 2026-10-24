package phantomcore

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

const directProbe = `{"outbound":{"type":"direct","tag":"p"}}`

func TestUrlTestMeasuresLatency(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { w.WriteHeader(204) }))
	defer srv.Close()
	ms, err := UrlTest(directProbe, srv.URL, 3000)
	if err != nil || ms <= 0 {
		t.Fatalf("UrlTest = %d, %v", ms, err)
	}
}

func TestServiceCheckFirstRuleWins(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		w.WriteHeader(400)
		_, _ = w.Write([]byte(`{"error":"User location is not supported"}`))
	}))
	defer srv.Close()
	check := `{"name":"t","url":"` + srv.URL + `","method":"GET","rules":[
	  {"match":"body_contains","value":"User location is not supported","verdict":"region_blocked"},
	  {"match":"status_equals","value":"400","verdict":"ok"}],"defaultVerdict":"unknown","timeoutMs":3000}`
	out, err := ServiceCheck(directProbe, check)
	if err != nil {
		t.Fatal(err)
	}
	var r struct {
		Verdict string
		Status  int
	}
	_ = json.Unmarshal([]byte(out), &r)
	if r.Verdict != "region_blocked" || r.Status != 400 {
		t.Fatalf("got %s", out)
	}
}

func TestServiceCheckNoMatchIsUnknown(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write([]byte("hello")) }))
	defer srv.Close()
	out, _ := ServiceCheck(directProbe, `{"name":"t","url":"`+srv.URL+`","method":"GET","rules":[],"timeoutMs":3000}`)
	if !strings.Contains(out, `"verdict":"unknown"`) {
		t.Fatalf("empty defaultVerdict must mean unknown, got %s", out)
	}
}

func TestHttpProbeReturnsBodyAndHeaders(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		w.Header().Set("X-Test", "1")
		_, _ = w.Write([]byte("loc=NL\nip=203.0.113.5\n"))
	}))
	defer srv.Close()
	out, err := HttpProbe(directProbe, `{"url":"`+srv.URL+`","method":"GET","timeoutMs":3000}`)
	if err != nil || !strings.Contains(out, "loc=NL") || !strings.Contains(out, "X-Test") {
		t.Fatalf("HttpProbe = %s, %v", out, err)
	}
}

func TestUrlTestUnreachableIsError(t *testing.T) {
	if _, err := UrlTest(directProbe, "http://127.0.0.1:1/", 1000); err == nil {
		t.Fatal("expected an error for a closed port")
	}
}

func TestProbeHTTPClientDoesNotRetainIdleConnections(t *testing.T) {
	client := outboundHTTPClient(context.Background(), nil, time.Second)
	transport, ok := client.Transport.(*http.Transport)
	if !ok || !transport.DisableKeepAlives {
		t.Fatal("throwaway probe clients must not retain idle sockets and goroutines")
	}
}

// Every XHTTP probe the app builds names the same Xray socks port; concurrent
// probes must each get their own.
func TestConcurrentXrayProbesDoNotCollide(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { w.WriteHeader(204) }))
	defer srv.Close()
	const port = "10808"
	probe := `{"outbound":{"type":"socks","tag":"x","server":"127.0.0.1","server_port":` + port + `,"version":"5"},
	 "xray":{"log":{"loglevel":"none"},
	  "inbounds":[{"tag":"socks-in","listen":"127.0.0.1","port":` + port + `,"protocol":"socks","settings":{"auth":"noauth","udp":true}}],
	  "outbounds":[{"tag":"direct","protocol":"freedom"}]}}`
	const probes = 2
	errs := make(chan error, probes)
	for range probes {
		go func() {
			_, err := UrlTest(probe, srv.URL, 5000)
			errs <- err
		}()
	}
	for range probes {
		if err := <-errs; err != nil {
			t.Fatalf("concurrent xray probe: %v", err)
		}
	}
}

func TestProbeSlotReleasedAfterPanic(t *testing.T) {
	buildProbeFunc = func(map[string]any, json.RawMessage) (*probeEnv, error) { panic("injected") }
	defer func() { buildProbeFunc = buildProbe }()
	_, err := UrlTest(directProbe, "http://127.0.0.1:1/", 1000)
	if err == nil || !strings.Contains(err.Error(), "injected") {
		t.Fatalf("UrlTest = %v, want the injected panic as an error", err)
	}
	if held := len(probeSlots); held != 0 {
		t.Fatalf("%d probe slot(s) still held after a panic", held)
	}
}
