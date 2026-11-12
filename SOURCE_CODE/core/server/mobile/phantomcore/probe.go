package phantomcore

// Probes measure one outbound outside the tunnel: each builds a throwaway box
// holding only that outbound (and Xray behind it when the server needs Xray),
// runs one test_utils probe through it and tears everything down.

import (
	"context"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"strconv"
	"strings"
	"time"

	"ThroneCore/internal/boxbox"
	"ThroneCore/test_utils"

	"github.com/sagernet/sing-box/adapter"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/metadata"
	"github.com/sagernet/sing/service"
	"github.com/xtls/xray-core/core"
)

const (
	probeTag = "probe"
	// detourTag names the second outbound of a chained probe (the group's
	// reference server); it is only ever dialed by probeTag.
	detourTag           = "probe-detour"
	maxConcurrentProbes = 16
	httpProbeBodyLimit  = 262144
	defaultProbeTimeout = 10 * time.Second
	xrayReadyTimeout    = 3 * time.Second
	probeCloseTimeout   = 2 * time.Second
)

// probeSlots caps the probes in flight: each one is a whole box, maybe Xray too.
var probeSlots = make(chan struct{}, maxConcurrentProbes)

// probeSpec is probeJson: {"outbound": <sing-box outbound>, "xray": <xray config> | null,
// "detour": <sing-box outbound> | null}. `detour` is optional and makes the probe measure a
// chain: the address is reached through the second outbound, exactly as the app will reach it.
type probeSpec struct {
	Outbound json.RawMessage `json:"outbound"`
	Xray     json.RawMessage `json:"xray"`
	Detour   json.RawMessage `json:"detour"`
}

type probeEnv struct {
	box    *boxbox.Box
	cancel context.CancelFunc
	xray   *core.Instance
}

// openProbe takes a probe slot and builds the environment; close gives both back.
func openProbe(probeJson string) (*probeEnv, error) {
	var spec probeSpec
	if err := json.Unmarshal([]byte(probeJson), &spec); err != nil {
		return nil, E.Cause(err, "decode probe")
	}
	var outbound map[string]any
	if err := json.Unmarshal(spec.Outbound, &outbound); err != nil || outbound == nil {
		return nil, E.New("probe has no outbound")
	}
	outbound["tag"] = probeTag

	probeSlots <- struct{}{}
	built := false
	defer func() {
		// Give the slot back on an error and on a panic alike; the caller's
		// recoverError still sees the panic.
		if !built {
			<-probeSlots
		}
	}()
	var detour map[string]any
	if hasXray(spec.Detour) {
		if err := json.Unmarshal(spec.Detour, &detour); err != nil || detour == nil {
			return nil, E.New("probe has an unreadable detour outbound")
		}
	}
	env, err := buildProbeFunc(outbound, detour, spec.Xray)
	if err != nil {
		return nil, err
	}
	built = true
	return env, nil
}

// buildProbeFunc is buildProbe; tests swap it to inject failures.
var buildProbeFunc = buildProbe

func buildProbe(outbound map[string]any, detour map[string]any, xrayJson json.RawMessage) (*probeEnv, error) {
	if detour != nil && hasXray(xrayJson) {
		// The Xray leg of a probe is a local socks inbound: pointing it through a
		// detour would send 127.0.0.1 through the reference, not the server.
		return nil, E.New("chained probes are sing-box only: this server is built by Xray")
	}
	platform := runningPlatform()
	env := &probeEnv{}
	if hasXray(xrayJson) {
		xrayConfig, err := isolateXrayPorts(xrayJson, outbound)
		if err != nil {
			return nil, err
		}
		instance, err := startXray(string(xrayConfig), platform)
		if err != nil {
			return nil, err
		}
		env.xray = instance
		if err = waitXrayInbounds(xrayConfig, xrayReadyTimeout); err != nil {
			env.closeXray()
			return nil, err
		}
	}
	config, err := json.Marshal(probeConfig(outbound, detour, platform != nil))
	if err != nil {
		env.closeXray()
		return nil, err
	}
	var platformInterface adapter.PlatformInterface
	if platform != nil {
		platformInterface = newProbePlatformAdapter(platform)
	}
	ctx := newBoxContext(platformInterface)
	options, err := parseOptions(ctx, string(config))
	if err != nil {
		env.closeXray()
		return nil, err
	}
	ctx, cancel := context.WithCancel(ctx)
	box, err := boxbox.New(boxbox.Options{Context: ctx, Options: options})
	if err != nil {
		cancel()
		env.closeXray()
		return nil, E.Cause(err, "create probe")
	}
	if err = box.Start(); err != nil {
		cancel()
		env.closeXray()
		return nil, E.Cause(err, "start probe")
	}
	env.box, env.cancel = box, cancel
	return env, nil
}

// probeConfig assembles the throwaway box a probe runs in: the measured outbound, the reference
// it is dialed through when one was given, and a direct fallback. route.final is the probe itself,
// so nothing else can be measured by accident.
func probeConfig(outbound map[string]any, detour map[string]any, autoDetect bool) map[string]any {
	outbounds := []any{outbound}
	if detour != nil {
		// The detour outbound is created first in the list only for readability; sing-box
		// resolves detours by tag, and refuses a missing one at start.
		detour["tag"] = detourTag
		outbound["detour"] = detourTag
		outbounds = append(outbounds, detour)
	}
	outbounds = append(outbounds, map[string]any{"type": "direct", "tag": "direct"})
	return map[string]any{
		"log":       map[string]any{"disabled": true},
		"outbounds": outbounds,
		// auto_detect_interface is what makes sing-box dialers call protect().
		"route": map[string]any{"final": probeTag, "auto_detect_interface": autoDetect},
	}
}

func (e *probeEnv) close() {
	e.box.CloseWithTimeout(e.cancel, probeCloseTimeout, func(...any) {}, false)
	e.closeXray()
	<-probeSlots
}

func (e *probeEnv) closeXray() {
	if e.xray != nil {
		_ = e.xray.Close()
	}
}

func (e *probeEnv) outbound() (adapter.Outbound, error) {
	outbound, found := service.FromContext[adapter.OutboundManager](e.box.Context()).Outbound(probeTag)
	if !found {
		return nil, E.New("probe outbound missing")
	}
	return outbound, nil
}

func hasXray(raw json.RawMessage) bool {
	trimmed := strings.TrimSpace(string(raw))
	return trimmed != "" && trimmed != "null"
}

// isolateXrayPorts moves every Xray inbound onto a free loopback port and points
// the probe outbound (the socks/http outbound that dials Xray) at the new port.
// The app gives every Xray probe the same fixed socks port, so without this two
// concurrent probes would fight over it. Same approach as xray.remapInbounds.
func isolateXrayPorts(xrayJson json.RawMessage, outbound map[string]any) (json.RawMessage, error) {
	var root map[string]json.RawMessage
	if err := json.Unmarshal(xrayJson, &root); err != nil {
		return nil, E.Cause(err, "decode xray config")
	}
	var inbounds []map[string]any
	if raw, ok := root["inbounds"]; ok {
		if err := json.Unmarshal(raw, &inbounds); err != nil {
			return nil, E.Cause(err, "decode xray inbounds")
		}
	}
	// Hold every probe listener until all ports are chosen: a released port can
	// be handed straight back out.
	var holders []net.Listener
	defer func() {
		for _, holder := range holders {
			_ = holder.Close()
		}
	}()
	moved := make(map[int]int, len(inbounds))
	for _, inbound := range inbounds {
		port, ok := inbound["port"].(float64)
		if !ok || port <= 0 {
			continue
		}
		host, _ := inbound["listen"].(string)
		if host == "" || host == "0.0.0.0" {
			host = "127.0.0.1"
		}
		holder, err := net.Listen("tcp", net.JoinHostPort(host, "0"))
		if err != nil {
			return nil, E.Cause(err, "no free port for xray on ", host)
		}
		holders = append(holders, holder)
		newPort := holder.Addr().(*net.TCPAddr).Port
		inbound["port"] = newPort
		moved[int(port)] = newPort
	}
	if len(moved) == 0 {
		return xrayJson, nil
	}
	if port, ok := outbound["server_port"].(float64); ok {
		if newPort, found := moved[int(port)]; found && isLoopbackHost(outbound["server"]) {
			outbound["server_port"] = newPort
		}
	}
	patched, err := json.Marshal(inbounds)
	if err != nil {
		return nil, err
	}
	root["inbounds"] = patched
	return json.Marshal(root)
}

func isLoopbackHost(server any) bool {
	host, _ := server.(string)
	if host == "localhost" {
		return true
	}
	ip := net.ParseIP(host)
	return ip != nil && ip.IsLoopback()
}

// waitXrayInbounds waits until every Xray inbound accepts connections, so a
// probe measures the server and not Xray's start-up.
func waitXrayInbounds(xrayJson json.RawMessage, timeout time.Duration) error {
	var config struct {
		Inbounds []struct {
			Listen string `json:"listen"`
			Port   int    `json:"port"`
		} `json:"inbounds"`
	}
	if err := json.Unmarshal(xrayJson, &config); err != nil {
		return E.Cause(err, "decode xray inbounds")
	}
	deadline := time.Now().Add(timeout)
	for _, inbound := range config.Inbounds {
		host := inbound.Listen
		if host == "" || host == "0.0.0.0" {
			host = "127.0.0.1"
		}
		address := net.JoinHostPort(host, strconv.Itoa(inbound.Port))
		for {
			conn, err := net.DialTimeout("tcp", address, 200*time.Millisecond)
			if err == nil {
				_ = conn.Close()
				break
			}
			if time.Now().After(deadline) {
				return E.Cause(err, "xray inbound ", address, " not ready")
			}
			time.Sleep(20 * time.Millisecond)
		}
	}
	return nil
}

func probeTimeout(timeoutMs int32) time.Duration {
	if timeoutMs <= 0 {
		return defaultProbeTimeout
	}
	return time.Duration(timeoutMs) * time.Millisecond
}

// UrlTest returns how long, in ms, a GET of url took through the outbound.
func UrlTest(probeJson string, url string, timeoutMs int32) (ms int32, err error) {
	defer recoverError(&err)
	env, err := openProbe(probeJson)
	if err != nil {
		return 0, err
	}
	defer env.close()
	result := test_utils.BatchURLTest(context.Background(), env.box, []string{probeTag}, url, 1, false, probeTimeout(timeoutMs))[0]
	if result.Error != nil {
		return 0, result.Error
	}
	ms = int32(result.Duration.Milliseconds())
	if ms <= 0 {
		// Under a millisecond is still a success; 0 would read as "not measured".
		ms = 1
	}
	return ms, nil
}

// headerPairs is the [[name, value], ...] form headers travel in.
type headerPairs [][2]string

func (h headerPairs) toMap() map[string]string {
	headers := make(map[string]string, len(h))
	for _, pair := range h {
		headers[pair[0]] = pair[1]
	}
	return headers
}

type httpProbeRequest struct {
	URL       string      `json:"url"`
	Method    string      `json:"method"`
	Headers   headerPairs `json:"headers"`
	Body      string      `json:"body"`
	TimeoutMs int32       `json:"timeoutMs"`
}

type httpProbeResponse struct {
	Status  int         `json:"status"`
	Headers headerPairs `json:"headers"`
	Body    string      `json:"body"`
}

// HttpProbe sends one request through the outbound and returns the response,
// the body cut at 256 KiB.
func HttpProbe(probeJson string, requestJson string) (out string, err error) {
	defer recoverError(&err)
	var request httpProbeRequest
	if err = json.Unmarshal([]byte(requestJson), &request); err != nil {
		return "", E.Cause(err, "decode request")
	}
	env, err := openProbe(probeJson)
	if err != nil {
		return "", err
	}
	defer env.close()
	outbound, err := env.outbound()
	if err != nil {
		return "", err
	}
	timeout := probeTimeout(request.TimeoutMs)
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	method := request.Method
	if method == "" {
		method = http.MethodGet
	}
	var payload io.Reader
	if request.Body != "" {
		payload = strings.NewReader(request.Body)
	}
	req, err := http.NewRequestWithContext(ctx, method, request.URL, payload)
	if err != nil {
		return "", err
	}
	for _, pair := range request.Headers {
		req.Header.Add(pair[0], pair[1])
	}
	resp, err := outboundHTTPClient(ctx, outbound, timeout).Do(req)
	if err != nil {
		return "", err
	}
	defer resp.Body.Close()
	body, err := io.ReadAll(io.LimitReader(resp.Body, httpProbeBodyLimit))
	if err != nil {
		return "", err
	}
	response := httpProbeResponse{Status: resp.StatusCode, Headers: headerPairs{}, Body: string(body)}
	for name, values := range resp.Header {
		for _, value := range values {
			response.Headers = append(response.Headers, [2]string{name, value})
		}
	}
	encoded, err := json.Marshal(response)
	return string(encoded), err
}

// outboundHTTPClient is test_utils' unexported one: every dial goes through the
// outbound and carries ctx.
func outboundHTTPClient(ctx context.Context, outbound adapter.Outbound, timeout time.Duration) *http.Client {
	return &http.Client{
		Transport: &http.Transport{
			// Every probe builds and destroys a new client. Keeping an idle connection alive
			// here leaves its goroutine and socket behind after the probe box is gone; a zero
			// IdleConnTimeout on a custom Transport would otherwise keep it indefinitely.
			DisableKeepAlives: true,
			DialContext: func(_ context.Context, network string, addr string) (net.Conn, error) {
				return outbound.DialContext(ctx, "tcp", metadata.ParseSocksaddr(addr))
			},
		},
		Timeout: timeout,
	}
}

type serviceCheckRequest struct {
	Name    string      `json:"name"`
	URL     string      `json:"url"`
	Method  string      `json:"method"`
	Headers headerPairs `json:"headers"`
	Body    string      `json:"body"`
	Rules   []struct {
		Match   string `json:"match"`
		Value   string `json:"value"`
		Header  string `json:"header"`
		Verdict string `json:"verdict"`
	} `json:"rules"`
	DefaultVerdict string `json:"defaultVerdict"`
	TimeoutMs      int32  `json:"timeoutMs"`
}

type serviceCheckResponse struct {
	Verdict     string `json:"verdict"`
	MatchedRule string `json:"matchedRule"`
	Status      int    `json:"status"`
	Error       string `json:"error"`
}

// ServiceCheck runs one desktop service check (test_utils.BatchServiceTest, its
// rules and verdicts as they are) through the outbound. A probe that cannot be
// built is an error; a request that fails is the verdict "unreachable".
func ServiceCheck(probeJson string, checkJson string) (out string, err error) {
	defer recoverError(&err)
	var check serviceCheckRequest
	if err = json.Unmarshal([]byte(checkJson), &check); err != nil {
		return "", E.Cause(err, "decode check")
	}
	spec := test_utils.ServiceCheckSpec{
		Name:           check.Name,
		URL:            check.URL,
		Method:         check.Method,
		Headers:        check.Headers.toMap(),
		Body:           check.Body,
		DefaultVerdict: check.DefaultVerdict,
	}
	for _, rule := range check.Rules {
		spec.Rules = append(spec.Rules, test_utils.ServiceRule{Match: rule.Match, Value: rule.Value, Header: rule.Header, Verdict: rule.Verdict})
	}
	env, err := openProbe(probeJson)
	if err != nil {
		return "", err
	}
	defer env.close()
	result := test_utils.BatchServiceTest(context.Background(), env.box, []string{probeTag}, spec, 1, probeTimeout(check.TimeoutMs))[0]
	response := serviceCheckResponse{Verdict: result.Verdict, MatchedRule: result.MatchedRule, Status: result.Status}
	if result.Error != nil {
		response.Error = result.Error.Error()
	}
	encoded, err := json.Marshal(response)
	return string(encoded), err
}

type speedTestResponse struct {
	DlBps int64 `json:"dlBps"`
	UlBps int64 `json:"ulBps"`
}

// SpeedTest measures throughput through the outbound: a download of url when
// one is given, otherwise download and upload against speedtest.net (the
// desktop's mode=full).
func SpeedTest(probeJson string, url string, timeoutMs int32) (out string, err error) {
	defer recoverError(&err)
	env, err := openProbe(probeJson)
	if err != nil {
		return "", err
	}
	defer env.close()
	full := url == ""
	result := test_utils.BatchSpeedTest(context.Background(), env.box, []string{probeTag},
		full, full, !full, url, probeTimeout(timeoutMs), false, 0)[0]
	if result.Error != nil {
		return "", result.Error
	}
	encoded, err := json.Marshal(speedTestResponse{DlBps: result.DlBps, UlBps: result.UlBps})
	return string(encoded), err
}
