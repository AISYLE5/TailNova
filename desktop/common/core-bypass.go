// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import (
	"net/netip"
	"runtime"
	"slices"
	"tailscale.com/ipn"
	"tailscale.com/tnpolicy"
	"tailscale.com/types/netmap"
	"tailscale.com/util/syspolicy/pkey"
)

func tailnovaValidateBypass(rules []bridge.RuleSpec) error {
	_, _, err := bridge.Normalize(rules, runtime.GOOS)
	return err
}
func tailnovaOverlaps(p netip.Prefix, protected []netip.Prefix) bool {
	for _, route := range protected {
		if route.Bits() > 0 && p.Overlaps(route) {
			return true
		}
	}
	return false
}
func (b *LocalBackend) tailnovaProtectedRoutesLocked(nm *netmap.NetworkMap) []netip.Prefix {
	routes := slices.Clone(b.currentNode().osRoutes())
	if nm != nil {
		for vip := range nm.GetIPVIPServiceMap() {
			routes = append(routes, netip.PrefixFrom(vip, vip.BitLen()))
		}
	}
	if f, ok := b.extHost.hooks.ExtraRouterConfigRoutes.GetOk(); ok {
		routes = f().AppendTo(routes)
	}
	return routes
}
func (b *LocalBackend) tailnovaBypassManagedLocked() bool {
	if b.isConfigLocked_Locked() {
		return true
	}
	managed, err := b.polc.HasAnyOf(pkey.ExitNodeID, pkey.ExitNodeIP)
	return managed || err != nil
}
func (b *LocalBackend) tailnovaEffectiveBypassLocked(rules []bridge.RuleSpec, nm *netmap.NetworkMap, system []netip.Prefix, prefs ipn.PrefsView) (routes []netip.Prefix, selectors []bridge.RuleSpec, states []string) {
	if len(rules) == 0 {
		return nil, nil, []string{}
	}
	protected := b.tailnovaProtectedRoutesLocked(nm)
	running := prefs.WantRunning() && nm != nil
	exit := prefs.ExitNodeID() != "" || prefs.ExitNodeIP().IsValid()
	selectors, routes, states = bridge.Eligible(rules, runtime.GOOS, running, exit, b.tailnovaBypassManagedLocked(), func(p netip.Prefix) bool { return tailnovaOverlaps(p, protected) || tailnovaOverlaps(p, system) })
	return
}

// A route/RPDB change does not imply interface addresses changed. Avoid
// reconfiguring the entire backend when there are no enabled bypass rules.
func (b *LocalBackend) tailnovaRouteChanged(prefixes []netip.Prefix) {
	b.mu.Lock()
	defer b.mu.Unlock()
	prefs := b.pm.CurrentPrefs()
	if !prefs.Valid() || !prefs.WantRunning() || b.state != ipn.Running {
		return
	}
	if !bridge.RouteEventRelevant(prefs.TailNovaBypassRules().AsSlice(), prefixes) {
		return
	}
	b.tailnovaEpoch++
	b.goTracker.Go(b.authReconfig)
}

// A route may have been successfully installed in Starting, before the UI
// session rotates on Running. Compare the underlying authoritative profile
// and owner rather than the transient UI session for read-only status.
func (b *LocalBackend) tailnovaBypassCurrentLocked() bool {
	return b.state == ipn.Running && b.tailnovaAppliedProfile != "" && b.tailnovaAppliedProfile == string(b.pm.CurrentProfile().ID()) && b.tailnovaAppliedAccount != "" && b.tailnovaAppliedAccount == tailnovaNetMapAccount(b.currentNode().NetMap())
}

// The router may fail asynchronously after an acknowledged WFP generation.
func (b *LocalBackend) tailnovaBypassStatesLocked() []string {
	states := slices.Clone(b.tailnovaStates)
	if b.health.RouterHealth() != nil {
		for i, state := range states {
			if state == "active" {
				states[i] = "error"
			}
		}
	}
	return states
}
