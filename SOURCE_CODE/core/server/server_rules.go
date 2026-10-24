//go:build !phantom_fork_rules

// v2: hot swap, phase B — replacing route and DNS rules in place.
//
// This is the build without the patched sing-box fork. The RPC exists and answers
// with a clear reason, which is all the GUI needs: it falls back to a full restart
// on any error string from ReplaceRules.
//
// The patched implementation lives in server_rules_fork.go behind the
// phantom_fork_rules build tag; script/dev/build_core.ps1 sets that tag when the
// fork under core/third_party/sing-box carries Router.ReplaceRules.
package main

import (
	"ThroneCore/internal/boxbox"

	E "github.com/sagernet/sing/common/exceptions"
)

func replaceRules(box *boxbox.Box, routeRules string, dnsRules string) error {
	return E.New("ReplaceRules needs a sing-box built with Router.ReplaceRules " +
		"(core/third_party/sing-box, build tag phantom_fork_rules); restart the profile instead")
}
