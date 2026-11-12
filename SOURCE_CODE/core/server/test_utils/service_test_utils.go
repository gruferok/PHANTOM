package test_utils

import (
	"context"
	"io"
	"net/http"
	"strconv"
	"strings"
	"time"

	"ThroneCore/internal/boxbox"

	"github.com/sagernet/sing-box/adapter"
)

var ServiceReporter resultBuffer[ServiceTestResult]

const ServiceTestTimeout = 8 * time.Second

// Enough to reach the error payload of every built-in check without letting a
// hostile endpoint stream us out of memory.
const serviceBodyLimit = 256 * 1024

// Verdicts. The GUI matches on these exact strings, so the wording is part of
// the contract, same as ErrTestAborted.
const (
	VerdictOK            = "ok"
	VerdictRegionBlocked = "region_blocked"
	VerdictUnreachable   = "unreachable"
	VerdictUnknown       = "unknown"
)

// Rule match kinds.
const (
	MatchBodyContains   = "body_contains"
	MatchStatusEquals   = "status_equals"
	MatchHeaderContains = "header_contains"
)

// One test of "does this outbound reach the service, and does the service
// accept the region it exits from". Rules are data so a wording change on the
// provider's side is fixed by editing a check, not by shipping a new build.
type ServiceRule struct {
	Match   string
	Value   string
	Header  string // only for MatchHeaderContains
	Verdict string
}

type ServiceCheckSpec struct {
	Name    string
	URL     string
	Method  string
	Headers map[string]string
	// Sent as-is for methods that take one; empty means no body at all. An RPC
	// endpoint expecting a JSON payload answers a bodyless POST with a parse
	// error instead of the verdict the check exists to read.
	Body  string
	Rules []ServiceRule
	// Verdict when the request completed but no rule matched. Empty means
	// VerdictUnknown: silence is not evidence of success.
	DefaultVerdict string
}

type ServiceTestResult struct {
	Tag         string
	Verdict     string
	MatchedRule string
	Status      int
	Duration    time.Duration
	Error       error
}

func BatchServiceTest(ctx context.Context, i *boxbox.Box, outboundTags []string, spec ServiceCheckSpec, maxConcurrency int, timeout time.Duration) []*ServiceTestResult {
	if timeout <= 0 {
		timeout = ServiceTestTimeout
	}

	results := runBatch(ctx, i, outboundTags, maxConcurrency, batchProbe[ServiceTestResult]{
		run: func(ctx context.Context, tag string, outbound adapter.Outbound) *ServiceTestResult {
			client := outboundHTTPClient(ctx, outbound, timeout)
			res := serviceTest(ctx, client, spec)
			res.Tag = tag
			return res
		},
		fail: func(tag string, err error) *ServiceTestResult {
			return &ServiceTestResult{Tag: tag, Verdict: VerdictUnreachable, Error: err}
		},
		publish: ServiceReporter.AddResult,
	})
	ServiceReporter.Reclaim(results)
	return results
}

func serviceTest(ctx context.Context, client *http.Client, spec ServiceCheckSpec) *ServiceTestResult {
	res := &ServiceTestResult{Verdict: VerdictUnreachable}

	method := spec.Method
	if method == "" {
		method = http.MethodGet
	}

	begin := time.Now()
	var payload io.Reader
	if spec.Body != "" {
		payload = strings.NewReader(spec.Body)
	}
	req, err := http.NewRequestWithContext(ctx, method, spec.URL, payload)
	if err != nil {
		res.Error = err
		return res
	}
	for k, v := range spec.Headers {
		req.Header.Set(k, v)
	}

	resp, err := client.Do(req)
	if err != nil {
		res.Duration = time.Since(begin)
		res.Error = err
		return res
	}
	defer resp.Body.Close()

	body, err := io.ReadAll(io.LimitReader(resp.Body, serviceBodyLimit))
	res.Duration = time.Since(begin)
	res.Status = resp.StatusCode
	if err != nil {
		res.Error = err
		return res
	}

	// A reachable endpoint is never "unreachable", whatever the rules decide.
	res.Verdict = defaultedVerdict(spec.DefaultVerdict)
	if rule, ok := firstMatch(spec.Rules, resp, string(body)); ok {
		res.Verdict = rule.Verdict
		res.MatchedRule = rule.Match + ":" + rule.Value
	}
	return res
}

func defaultedVerdict(v string) string {
	if v == "" {
		return VerdictUnknown
	}
	return v
}

// First match wins, so callers order rules from most specific to least.
func firstMatch(rules []ServiceRule, resp *http.Response, body string) (ServiceRule, bool) {
	for _, rule := range rules {
		if ruleMatches(rule, resp, body) {
			return rule, true
		}
	}
	return ServiceRule{}, false
}

func ruleMatches(rule ServiceRule, resp *http.Response, body string) bool {
	switch rule.Match {
	case MatchBodyContains:
		return rule.Value != "" && strings.Contains(body, rule.Value)
	case MatchStatusEquals:
		want, err := strconv.Atoi(rule.Value)
		return err == nil && resp.StatusCode == want
	case MatchHeaderContains:
		return rule.Header != "" && rule.Value != "" &&
			strings.Contains(resp.Header.Get(rule.Header), rule.Value)
	default:
		return false
	}
}
