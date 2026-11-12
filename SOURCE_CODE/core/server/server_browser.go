package main

import (
	"context"

	"ThroneCore/gen"
	"ThroneCore/internal/browsercdp"
)

// BrowserCookies hands the GUI the live cookies of the local Chromium it runs for
// session checks, or closes that browser. The work is in internal/browsercdp; this
// only adapts it to the RPC. Cookie values are never logged here.
func (s *server) BrowserCookies(ctx context.Context, in *gen.BrowserCookiesReq) (*gen.BrowserCookiesResp, error) {
	out := &gen.BrowserCookiesResp{Error: To("")}
	port := int(in.GetCdpPort())
	if in.GetMinimizeWindow() {
		if err := browsercdp.MinimizeWindows(ctx, port); err != nil {
			out.Error = To(err.Error())
		}
		return out, nil
	}
	if in.GetCloseBrowser() {
		if err := browsercdp.CloseBrowser(ctx, port); err != nil {
			out.Error = To(err.Error())
		}
		return out, nil
	}
	cookies, err := browsercdp.Cookies(ctx, port, in.GetUrl())
	if err != nil {
		out.Error = To(err.Error())
		return out, nil
	}
	for _, c := range cookies {
		out.Cookies = append(out.Cookies, &gen.BrowserCookie{
			Name:   To(c.Name),
			Value:  To(c.Value),
			Domain: To(c.Domain),
		})
	}
	return out, nil
}
