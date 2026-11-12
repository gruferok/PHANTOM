// Package browsercdp reads cookies out of a locally running Chromium over the
// DevTools protocol.
//
// Why it exists: a Google session copied out of a browser by hand dies within
// about half an hour - Google rotates __Secure-*PSIDTS and SIDCC - while the
// browser that holds it keeps it fresh. Asking that browser for its cookies at
// the moment they are needed is what keeps the AI Studio session check alive.
//
// Only 127.0.0.1 is ever dialled, whatever the browser claims its debugger
// address is: this hands out session cookies, and must not be pointed anywhere
// else by a crafted reply.
package browsercdp

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"time"

	"github.com/coder/websocket"
)

// Timeout bounds one whole exchange with the browser.
const Timeout = 5 * time.Second

// A cookie jar holds more than the 32 KiB coder/websocket allows by default.
const readLimit = 16 << 20

type Cookie struct {
	Name   string
	Value  string
	Domain string
}

// Cookies returns the browser's cookies that would be sent to rawURL's host:
// those whose domain is the host itself or a dot-suffix of it.
func Cookies(ctx context.Context, port int, rawURL string) ([]Cookie, error) {
	return cookiesWithTimeout(ctx, port, rawURL, Timeout)
}

func cookiesWithTimeout(ctx context.Context, port int, rawURL string, timeout time.Duration) ([]Cookie, error) {
	parsed, err := url.Parse(rawURL)
	if err != nil || parsed.Hostname() == "" {
		return nil, fmt.Errorf("the check URL has no host: %q", rawURL)
	}
	host := parsed.Hostname()

	ctx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()

	raw, err := call(ctx, port, "Storage.getCookies")
	if err != nil {
		return nil, err
	}
	var result struct {
		Cookies []struct {
			Name   string `json:"name"`
			Value  string `json:"value"`
			Domain string `json:"domain"`
		} `json:"cookies"`
	}
	if err := json.Unmarshal(raw, &result); err != nil {
		return nil, fmt.Errorf("unreadable Storage.getCookies reply: %w", err)
	}
	var out []Cookie
	for _, c := range result.Cookies {
		if !hostMatches(host, c.Domain) {
			continue
		}
		out = append(out, Cookie{Name: c.Name, Value: c.Value, Domain: c.Domain})
	}
	return out, nil
}

// CloseBrowser asks the browser to shut down cleanly, so it writes its cookie
// store before exiting.
func CloseBrowser(ctx context.Context, port int) error {
	ctx, cancel := context.WithTimeout(ctx, Timeout)
	defer cancel()
	_, err := call(ctx, port, "Browser.close")
	return err
}

// hostMatches is the cookie domain rule: exact, or host ends in "."+domain.
func hostMatches(host, domain string) bool {
	host = strings.ToLower(host)
	domain = strings.ToLower(strings.TrimPrefix(domain, "."))
	if domain == "" {
		return false
	}
	return host == domain || strings.HasSuffix(host, "."+domain)
}

// MinimizeWindows minimizes every browser window, without activating any. The
// background instance must not sit in front of the user or take focus.
func MinimizeWindows(ctx context.Context, port int) error {
	ctx, cancel := context.WithTimeout(ctx, Timeout)
	defer cancel()
	s, err := open(ctx, port)
	if err != nil {
		return err
	}
	defer s.close()

	raw, err := s.send(ctx, "Target.getTargets", nil)
	if err != nil {
		return err
	}
	var targets struct {
		TargetInfos []struct {
			TargetID string `json:"targetId"`
			Type     string `json:"type"`
		} `json:"targetInfos"`
	}
	if err := json.Unmarshal(raw, &targets); err != nil {
		return fmt.Errorf("unreadable Target.getTargets reply: %w", err)
	}
	seen := map[int]bool{}
	for _, t := range targets.TargetInfos {
		if t.Type != "page" {
			continue
		}
		raw, err := s.send(ctx, "Browser.getWindowForTarget", map[string]any{"targetId": t.TargetID})
		if err != nil {
			continue
		}
		var window struct {
			WindowID int `json:"windowId"`
		}
		if json.Unmarshal(raw, &window) != nil || seen[window.WindowID] {
			continue
		}
		seen[window.WindowID] = true
		if _, err := s.send(ctx, "Browser.setWindowBounds", map[string]any{
			"windowId": window.WindowID,
			"bounds":   map[string]any{"windowState": "minimized"},
		}); err != nil {
			return err
		}
	}
	if len(seen) == 0 {
		return errors.New("the browser has no window to minimize")
	}
	return nil
}

// call sends one browser-level command and returns its "result".
func call(ctx context.Context, port int, method string) (json.RawMessage, error) {
	s, err := open(ctx, port)
	if err != nil {
		return nil, err
	}
	defer s.close()
	return s.send(ctx, method, nil)
}

type session struct {
	conn *websocket.Conn
	next int
}

// open connects to the browser-level DevTools endpoint on 127.0.0.1:port.
func open(ctx context.Context, port int) (*session, error) {
	if port <= 0 || port > 65535 {
		return nil, fmt.Errorf("invalid DevTools port %d", port)
	}
	base := "127.0.0.1:" + strconv.Itoa(port)

	req, err := http.NewRequestWithContext(ctx, http.MethodGet, "http://"+base+"/json/version", nil)
	if err != nil {
		return nil, err
	}
	// Never through a proxy: this is a loopback conversation.
	client := &http.Client{Transport: &http.Transport{Proxy: nil}}
	resp, err := client.Do(req)
	if err != nil {
		return nil, fmt.Errorf("the browser does not answer on port %d: %w", port, err)
	}
	var version struct {
		WebSocketDebuggerURL string `json:"webSocketDebuggerUrl"`
	}
	err = json.NewDecoder(resp.Body).Decode(&version)
	_ = resp.Body.Close()
	if err != nil {
		return nil, fmt.Errorf("unreadable /json/version: %w", err)
	}
	wsURL, err := url.Parse(version.WebSocketDebuggerURL)
	if err != nil || wsURL.Path == "" {
		return nil, errors.New("the browser gave no webSocketDebuggerUrl")
	}

	// Only the path is taken from the reply; the address is always ours.
	conn, _, err := websocket.Dial(ctx, "ws://"+base+wsURL.Path, &websocket.DialOptions{
		HTTPClient: client,
	})
	if err != nil {
		return nil, fmt.Errorf("DevTools websocket: %w", err)
	}
	conn.SetReadLimit(readLimit)
	return &session{conn: conn}, nil
}

func (s *session) close() { _ = s.conn.CloseNow() }

func (s *session) send(ctx context.Context, method string, params map[string]any) (json.RawMessage, error) {
	s.next++
	id := s.next
	msg := map[string]any{"id": id, "method": method}
	if params != nil {
		msg["params"] = params
	}
	request, _ := json.Marshal(msg)
	if err := s.conn.Write(ctx, websocket.MessageText, request); err != nil {
		return nil, fmt.Errorf("DevTools write: %w", err)
	}
	for {
		_, data, err := s.conn.Read(ctx)
		if err != nil {
			return nil, fmt.Errorf("DevTools read: %w", err)
		}
		var reply struct {
			ID     int             `json:"id"`
			Result json.RawMessage `json:"result"`
			Error  *struct {
				Message string `json:"message"`
			} `json:"error"`
		}
		if json.Unmarshal(data, &reply) != nil || reply.ID != id {
			continue // an event, or an answer to something else
		}
		if reply.Error != nil {
			return nil, fmt.Errorf("%s: %s", method, reply.Error.Message)
		}
		return reply.Result, nil
	}
}
