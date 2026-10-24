//go:build phantom_fork_rules

// v2: hot swap, phase B — replacing route and DNS rules in place.
//
// This is the build against the patched fork in core/third_party/sing-box, whose
// route.Router and dns.Router carry ReplaceRules (see that directory's
// PHANTOM-FORK.md). The build scripts set the phantom_fork_rules tag when the patch
// is there; without it server_rules.go answers with the reason instead.
package main

import (
	"ThroneCore/internal/boxbox"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/json"
	"github.com/sagernet/sing/service"
)

// The fork's routers, reached as interfaces so this file needs nothing from the
// concrete types boxbox holds.
type routeRuleReplacer interface {
	ReplaceRules(rules []option.Rule) error
}

type dnsRuleReplacer interface {
	ReplaceRules(rules []option.DNSRule) error
}

// replaceRules swaps the rules of the running instance. An empty string leaves that
// half alone; an empty JSON array ("[]") means "no rules", which is a different
// thing. Callers hold lifecycleMu.
func replaceRules(box *boxbox.Box, routeRules string, dnsRules string) error {
	if routeRules == "" && dnsRules == "" {
		return E.New("replace rules: nothing to replace")
	}

	// Both halves are parsed before either is applied, in the box's own context, so
	// the registries are the running ones and a malformed request changes nothing.
	boxCtx := box.Context()
	var (
		parsedRoute []option.Rule
		parsedDNS   []option.DNSRule
		err         error
	)
	if routeRules != "" {
		parsedRoute, err = json.UnmarshalExtendedContext[[]option.Rule](boxCtx, []byte(routeRules))
		if err != nil {
			return E.Cause(err, "replace rules: parse route rules")
		}
	}
	if dnsRules != "" {
		parsedDNS, err = json.UnmarshalExtendedContext[[]option.DNSRule](boxCtx, []byte(dnsRules))
		if err != nil {
			return E.Cause(err, "replace rules: parse DNS rules")
		}
	}

	var router routeRuleReplacer
	if routeRules != "" {
		asReplacer, ok := box.Router().(routeRuleReplacer)
		if !ok {
			return E.New("replace rules: this sing-box has no route.Router.ReplaceRules")
		}
		router = asReplacer
	}
	var dnsRouter dnsRuleReplacer
	if dnsRules != "" {
		found := service.FromContext[adapter.DNSRouter](boxCtx)
		if found == nil {
			return E.New("replace rules: no DNS router")
		}
		asReplacer, ok := found.(dnsRuleReplacer)
		if !ok {
			return E.New("replace rules: this sing-box has no dns.Router.ReplaceRules")
		}
		dnsRouter = asReplacer
	}

	// DNS first: it is the stricter of the two (legacy-mode and fake-IP checks on
	// top of the rule build), so it is the likelier to refuse, and refusing before
	// anything has been published is the cheap outcome. If the route half then
	// fails the instance is left half replaced — the caller's answer to any error
	// here is a full restart, which settles it.
	if dnsRouter != nil {
		if err = dnsRouter.ReplaceRules(parsedDNS); err != nil {
			return err
		}
	}
	if router != nil {
		if err = router.ReplaceRules(parsedRoute); err != nil {
			if dnsRouter != nil {
				return E.Cause(err, "replace rules: the DNS rules were already replaced, restart the profile")
			}
			return err
		}
	}
	return nil
}
