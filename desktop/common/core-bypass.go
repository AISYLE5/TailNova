// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import (
	"fmt"
	"net/netip"
	"runtime"
	"slices"

	"tailscale.com/types/netmap"
	"tailscale.com/util/syspolicy/pkey"
)

var tailnovaReserved = []netip.Prefix{
	netip.MustParsePrefix("0.0.0.0/8"), netip.MustParsePrefix("100.64.0.0/10"),
	netip.MustParsePrefix("127.0.0.0/8"), netip.MustParsePrefix("169.254.0.0/16"),
	netip.MustParsePrefix("192.0.0.0/24"), netip.MustParsePrefix("192.0.2.0/24"),
	netip.MustParsePrefix("198.18.0.0/15"), netip.MustParsePrefix("198.51.100.0/24"),
	netip.MustParsePrefix("203.0.113.0/24"), netip.MustParsePrefix("224.0.0.0/4"),
	netip.MustParsePrefix("240.0.0.0/4"),
}

func tailnovaValidateBypass(routes []netip.Prefix) error {
	if len(routes) > 16 {
		return fmt.Errorf("at most 16 TailNova bypass CIDRs are supported")
	}
	seen := make(map[netip.Prefix]bool, len(routes))
	for _, p := range routes {
		if !p.IsValid() || !p.Addr().Is4() || p.Bits() == 0 || p != p.Masked() {
			return fmt.Errorf("invalid canonical IPv4 bypass CIDR: %v", p)
		}
		if seen[p] {
			return fmt.Errorf("duplicate bypass CIDR: %v", p)
		}
		seen[p] = true
		if tailnovaOverlaps(p, tailnovaReserved) {
			return fmt.Errorf("reserved bypass CIDR: %v", p)
		}
	}
	return nil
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
	routes := b.currentNode().osRoutes()
	if nm != nil {
		for vip := range nm.GetIPVIPServiceMap() {
			routes = append(routes, netip.PrefixFrom(vip, vip.BitLen()))
		}
	}
	if extensionRoutesFx, ok := b.extHost.hooks.ExtraRouterConfigRoutes.GetOk(); ok {
		routes = extensionRoutesFx().AppendTo(routes)
	}
	return routes
}

func (b *LocalBackend) tailnovaBypassManagedLocked() bool {
	// An administrator-mandated exit node may not be locally bypassed.
	// Failure reading policy must also not permit bypass.
	if b.isConfigLocked_Locked() {
		return true
	}
	managed, err := b.polc.HasAnyOf(pkey.ExitNodeID, pkey.ExitNodeIP)
	return err != nil || managed
}

func (b *LocalBackend) tailnovaCheckBypassLocked(routes []netip.Prefix) error {
	if runtime.GOOS != "linux" && runtime.GOOS != "windows" {
		return fmt.Errorf("TailNova desktop bypass unsupported")
	}
	if err := tailnovaValidateBypass(routes); err != nil {
		return err
	}
	if b.tailnovaBypassManagedLocked() {
		return fmt.Errorf("exit node is managed by policy; bypass is unavailable")
	}
	protected := b.tailnovaProtectedRoutesLocked(b.currentNode().NetMap())
	for _, p := range routes {
		if tailnovaOverlaps(p, protected) {
			return fmt.Errorf("bypass overlaps a Tailnet or accepted subnet route: %v", p)
		}
	}
	return nil
}

func (b *LocalBackend) tailnovaEffectiveBypassLocked(routes []netip.Prefix, nm *netmap.NetworkMap) []netip.Prefix {
	if len(routes) == 0 || nm == nil || tailnovaValidateBypass(routes) != nil || b.tailnovaBypassManagedLocked() {
		return nil
	}
	return tailnovaFilterBypass(routes, b.tailnovaProtectedRoutesLocked(nm))
}

func tailnovaFilterBypass(routes, protected []netip.Prefix) []netip.Prefix {
	var effective []netip.Prefix
	for _, p := range routes {
		// An accepted subnet can arrive after the initial save: fail closed.
		if !tailnovaOverlaps(p, protected) {
			effective = append(effective, p)
		}
	}
	slices.SortFunc(effective, netip.Prefix.Compare)
	return effective
}
