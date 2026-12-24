// SPDX-License-Identifier: BSD-3-Clause
package router

import (
	"fmt"
	"net/netip"
	"slices"

	"go4.org/netipx"
)

// TailNovaLocalRoutes is the desired native throw/WFP allow list.
func (c *Config) TailNovaLocalRoutes() []netip.Prefix {
	if len(c.TailNovaBypassRoutes) == 0 {
		return c.LocalRoutes
	}
	routes := append(slices.Clone(c.LocalRoutes), c.TailNovaBypassRoutes...)
	slices.SortFunc(routes, netip.Prefix.Compare)
	return slices.Compact(routes)
}

// TailNovaSystemRoutes keeps the original Config.Routes for default-route intent
// and WFP kill-switch decisions. Linux uses throw routes to escape table 52;
// Windows instead excludes the allowed ranges from the TUN default route.
// Explicit peer, service and accepted subnet routes are never rewritten.
func (c *Config) TailNovaSystemRoutes(windows bool) []netip.Prefix {
	if len(c.TailNovaBypassRoutes) == 0 {
		return c.Routes
	}
	var out []netip.Prefix
	for _, route := range c.Routes {
		var exclusions []netip.Prefix
		if windows && route.Addr().Is4() && route.Bits() == 0 {
			// Splitting a default route can otherwise steal formerly preferred LAN/VM routes.
			exclusions = c.TailNovaLocalRoutes()
		} else if slices.Contains(c.TailNovaForcedLANRoutes, route) {
			exclusions = c.TailNovaBypassRoutes
		}
		if len(exclusions) == 0 {
			out = append(out, route)
			continue
		}
		var builder netipx.IPSetBuilder
		builder.AddPrefix(route)
		for _, p := range exclusions {
			if p.Overlaps(route) {
				builder.RemovePrefix(p)
			}
		}
		set, err := builder.IPSet()
		if err != nil {
			out = append(out, route)
			continue
		}
		out = append(out, set.Prefixes()...)
	}
	slices.SortFunc(out, netip.Prefix.Compare)
	return slices.Compact(out)
}

// TailNovaPrepareRouteSwaps removes stale throw routes before any new additions
// (dynamic policy/peer conflicts must not be kept if another addition fails).
// TUN and throw entries at the same destination cannot safely be swapped by
// add-before-delete; delete the exact tracked old entry, then let cidrDiff add
// the new type. The default TUN route covers transition gaps. Never forget a
// route whose deletion failed.
func TailNovaPrepareRouteSwaps(oldLocal, oldTunnel map[netip.Prefix]bool, newLocal, newTunnel []netip.Prefix, delLocal, delTunnel func(netip.Prefix) error) error {
	for p := range oldLocal {
		if !slices.Contains(newLocal, p) {
			if err := delLocal(p); err != nil {
				return fmt.Errorf("remove stale bypass route %v: %w", p, err)
			}
			delete(oldLocal, p)
		}
	}
	for p := range oldTunnel {
		if slices.Contains(newLocal, p) && !slices.Contains(newTunnel, p) {
			if err := delTunnel(p); err != nil {
				return fmt.Errorf("replace TUN route with bypass %v: %w", p, err)
			}
			delete(oldTunnel, p)
		}
	}
	return nil
}
