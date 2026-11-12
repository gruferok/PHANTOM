package browsercdp

import (
	"context"
	"encoding/json"
	"net"
	"net/http"
	"net/http/httptest"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/coder/websocket"
)

// fakeBrowser speaks just enough of the DevTools protocol: /json/version and a
// browser websocket that answers Storage.getCookies and Browser.close.
type fakeBrowser struct {
	srv     *httptest.Server
	cookies []map[string]any
	// Delay before answering on the websocket, for the timeout test.
	delay  time.Duration
	closed chan struct{}
	minimized chan int
}

func newFakeBrowser(t *testing.T, cookies []map[string]any, delay time.Duration) *fakeBrowser {
	t.Helper()
	fb := &fakeBrowser{cookies: cookies, delay: delay, closed: make(chan struct{}, 1), minimized: make(chan int, 4)}
	mux := http.NewServeMux()
	mux.HandleFunc("/json/version", func(w http.ResponseWriter, r *http.Request) {
		// A real browser names its own host here; the client must not trust it.
		_ = json.NewEncoder(w).Encode(map[string]string{
			"Browser":              "Chrome/140",
			"webSocketDebuggerUrl": "ws://somewhere.example:1/devtools/browser/abc",
		})
	})
	mux.HandleFunc("/devtools/browser/abc", func(w http.ResponseWriter, r *http.Request) {
		c, err := websocket.Accept(w, r, nil)
		if err != nil {
			return
		}
		defer c.CloseNow()
		ctx := r.Context()
		for {
			_, data, err := c.Read(ctx)
			if err != nil {
				return
			}
			var req struct {
				ID     int    `json:"id"`
				Method string `json:"method"`
				Params struct {
					TargetID string `json:"targetId"`
					WindowID int    `json:"windowId"`
					Bounds   struct {
						WindowState string `json:"windowState"`
					} `json:"bounds"`
				} `json:"params"`
			}
			_ = json.Unmarshal(data, &req)
			if fb.delay > 0 {
				time.Sleep(fb.delay)
			}
			// An unrelated event first: a client must match the reply by id.
			_ = c.Write(ctx, websocket.MessageText, []byte(`{"method":"Target.targetCreated","params":{}}`))
			var resp []byte
			switch req.Method {
			case "Storage.getCookies":
				resp, _ = json.Marshal(map[string]any{"id": req.ID, "result": map[string]any{"cookies": fb.cookies}})
			case "Target.getTargets":
				resp, _ = json.Marshal(map[string]any{"id": req.ID, "result": map[string]any{"targetInfos": []map[string]any{
					{"targetId": "T1", "type": "page"}, {"targetId": "T2", "type": "page"}, {"targetId": "SW", "type": "service_worker"},
				}}})
			case "Browser.getWindowForTarget":
				resp, _ = json.Marshal(map[string]any{"id": req.ID, "result": map[string]any{"windowId": 7}})
			case "Browser.setWindowBounds":
				if req.Params.Bounds.WindowState == "minimized" {
					fb.minimized <- req.Params.WindowID
				}
				resp, _ = json.Marshal(map[string]any{"id": req.ID, "result": map[string]any{}})
			case "Browser.close":
				resp, _ = json.Marshal(map[string]any{"id": req.ID, "result": map[string]any{}})
				fb.closed <- struct{}{}
			default:
				resp, _ = json.Marshal(map[string]any{"id": req.ID, "error": map[string]any{"message": "unknown"}})
			}
			_ = c.Write(ctx, websocket.MessageText, resp)
		}
	})
	fb.srv = httptest.NewServer(mux)
	t.Cleanup(fb.srv.Close)
	return fb
}

func (fb *fakeBrowser) port(t *testing.T) int {
	_, portText, _ := net.SplitHostPort(strings.TrimPrefix(fb.srv.URL, "http://"))
	port, err := strconv.Atoi(portText)
	if err != nil {
		t.Fatal(err)
	}
	return port
}

func sampleCookies() []map[string]any {
	return []map[string]any{
		{"name": "SAPISID", "value": "v1", "domain": ".google.com"},
		{"name": "SID", "value": "v2", "domain": ".google.com"},
		{"name": "NID", "value": "v3", "domain": "clients6.google.com"},
		{"name": "OTHER", "value": "v4", "domain": ".youtube.com"},
		{"name": "EXACT", "value": "v5", "domain": "alkalimakersuite-pa.clients6.google.com"},
		{"name": "SUFFIXTRAP", "value": "v6", "domain": "gle.com"},
	}
}

func names(cookies []Cookie) string {
	var out []string
	for _, c := range cookies {
		out = append(out, c.Name)
	}
	return strings.Join(out, ",")
}

func TestCookiesFiltersByHost(t *testing.T) {
	fb := newFakeBrowser(t, sampleCookies(), 0)
	got, err := Cookies(context.Background(), fb.port(t),
		"https://alkalimakersuite-pa.clients6.google.com/$rpc/x/ListModels")
	if err != nil {
		t.Fatal(err)
	}
	if want := "SAPISID,SID,NID,EXACT"; names(got) != want {
		t.Fatalf("names = %s, want %s", names(got), want)
	}
	if got[0].Value != "v1" || got[0].Domain != ".google.com" {
		t.Fatalf("first cookie not carried through intact")
	}
}

func TestCookiesBadURL(t *testing.T) {
	fb := newFakeBrowser(t, sampleCookies(), 0)
	if _, err := Cookies(context.Background(), fb.port(t), "not a url"); err == nil {
		t.Fatal("expected an error for a URL without a host")
	}
}

func TestCookiesBadPort(t *testing.T) {
	// Grab a free port and release it: nothing listens there now.
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	port := l.Addr().(*net.TCPAddr).Port
	_ = l.Close()
	if _, err := Cookies(context.Background(), port, "https://google.com/"); err == nil {
		t.Fatal("expected an error when nothing listens on the port")
	}
	if _, err := Cookies(context.Background(), 0, "https://google.com/"); err == nil {
		t.Fatal("expected an error for port 0")
	}
	if _, err := Cookies(context.Background(), 70000, "https://google.com/"); err == nil {
		t.Fatal("expected an error for an out-of-range port")
	}
}

func TestCookiesTimeout(t *testing.T) {
	fb := newFakeBrowser(t, sampleCookies(), 2*time.Second)
	start := time.Now()
	_, err := cookiesWithTimeout(context.Background(), fb.port(t), "https://google.com/", 300*time.Millisecond)
	if err == nil {
		t.Fatal("expected a timeout")
	}
	if time.Since(start) > 1500*time.Millisecond {
		t.Fatalf("timeout not honoured: took %v", time.Since(start))
	}
}

func TestCloseBrowser(t *testing.T) {
	fb := newFakeBrowser(t, nil, 0)
	if err := CloseBrowser(context.Background(), fb.port(t)); err != nil {
		t.Fatal(err)
	}
	select {
	case <-fb.closed:
	case <-time.After(time.Second):
		t.Fatal("Browser.close was not sent")
	}
}

func TestHostMatches(t *testing.T) {
	cases := []struct {
		host, domain string
		want         bool
	}{
		{"a.google.com", ".google.com", true},
		{"a.google.com", "google.com", true},
		{"google.com", ".google.com", true},
		{"a.google.com", "a.google.com", true},
		{"a.google.com", "gle.com", false},
		{"a.google.com", "b.google.com", false},
		{"a.google.com", "", false},
		{"A.Google.com", ".google.COM", true},
	}
	for _, c := range cases {
		if got := hostMatches(c.host, c.domain); got != c.want {
			t.Errorf("hostMatches(%q, %q) = %v, want %v", c.host, c.domain, got, c.want)
		}
	}
}

func TestMinimizeWindows(t *testing.T) {
	fb := newFakeBrowser(t, nil, 0)
	if err := MinimizeWindows(context.Background(), fb.port(t)); err != nil {
		t.Fatal(err)
	}
	select {
	case id := <-fb.minimized:
		if id != 7 {
			t.Fatalf("minimized window %d, want 7", id)
		}
	case <-time.After(time.Second):
		t.Fatal("Browser.setWindowBounds minimized was not sent")
	}
	// Two pages in one window: minimized once.
	select {
	case <-fb.minimized:
		t.Fatal("the same window was minimized twice")
	default:
	}
}
