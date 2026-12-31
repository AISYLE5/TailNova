// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"net"
	"net/netip"
	"strings"
)

type interfaceState struct {
	name      string
	index     uint64
	addresses []netip.Addr
}

func localInterfaces() []interfaceState {
	ifaces, err := net.Interfaces()
	if err != nil {
		return nil
	}
	var result []interfaceState
	for _, iface := range ifaces {
		lower := strings.ToLower(iface.Name)
		if iface.Flags&net.FlagUp == 0 || iface.Flags&net.FlagLoopback != 0 || strings.HasPrefix(lower, "tailscale") || strings.HasPrefix(lower, "tailnova") {
			continue
		}
		state := interfaceState{name: iface.Name, index: uint64(iface.Index)}
		addrs, _ := iface.Addrs()
		for _, a := range addrs {
			p, e := netip.ParsePrefix(a.String())
			if e == nil && !p.Addr().IsLinkLocalUnicast() {
				state.addresses = append(state.addresses, p.Addr())
			}
		}
		result = append(result, state)
	}
	return result
}
func readyInterface(r RuleSpec, dst netip.Prefix, ifaces []interfaceState) string {
	var scope netip.Prefix
	if r.LocalNetwork != "" {
		scope, _ = netip.ParsePrefix(r.LocalNetwork)
	}
	found := false
	for _, iface := range ifaces {
		if r.Interface != "system" && r.Interface != iface.name {
			continue
		}
		found = true
		family, match := false, !scope.IsValid()
		for _, a := range iface.addresses {
			if a.BitLen() == dst.Addr().BitLen() {
				family = true
			}
			if scope.IsValid() && scope.Contains(a) {
				match = true
			}
		}
		if family && match {
			return ""
		}
	}
	if !found {
		return "interface"
	}
	return "network"
}

// Select eligible rules without conflating a stored rule with installed routing.
func Eligible(rules []RuleSpec, platform string, running, exit, managed bool, blocked func(netip.Prefix) bool) (eligible []RuleSpec, routes []netip.Prefix, states []string) {
	normalized, entries, err := Normalize(rules, platform)
	states = make([]string, len(rules))
	for i := range states {
		states[i] = "error"
	}
	if err != nil {
		return
	}
	pinPlan(normalized, entries)
	var ifaces []interfaceState
	var interfacesLoaded bool
	var eligibleRows []int
	var routeReady func(RuleSpec, netip.Prefix) (string, string)
	for i, r := range normalized {
		dst, _ := netip.ParsePrefix(r.Destination)
		state := "active"
		switch {
		case !r.Enabled:
			state = "off"
		case !running:
			state = "stopped"
		case managed:
			state = "managed"
		case r.When == "exit" && !exit:
			state = "exit"
		case blocked(dst) && !(platform == "linux" && dst.Addr().Is4() && cgnat.Contains(dst.Addr()) && dst.Bits() >= cgnat.Bits()):
			state = "protected"
		default:
			if !interfacesLoaded {
				ifaces = localInterfaces()
				interfacesLoaded = true
			}
			if r.Interface != "system" {
				if reason := readyInterface(r, dst, ifaces); reason != "" {
					state = reason
					break
				}
			}
			if routeReady == nil {
				routeReady = newRouteReadiness(ifaces)
			}
			if reason, resolved := routeReady(r, dst); reason != "" {
				state = reason
			} else if r.Interface == "system" && r.LocalNetwork != "" {
				r.Interface = resolved
			}
		}
		states[i] = state
		if state != "active" {
			continue
		}
		eligible = append(eligible, r)
		eligibleRows = append(eligibleRows, i)
	}
	if platform == "windows" {
		// Two system-scoped rules can resolve to different adapter LUIDs
		// after validation. WFP cannot safely enforce competing egresses on
		// overlapping address ranges; leave only those rows waiting.
		bad := make([]bool, len(eligible))
		for i, r := range eligible {
			p, _ := netip.ParsePrefix(r.Destination)
			for j := 0; j < i; j++ {
				q, _ := netip.ParsePrefix(eligible[j].Destination)
				if r.Interface != eligible[j].Interface && p.Overlaps(q) {
					bad[i] = true
					bad[j] = true
				}
			}
		}
		kept := eligible[:0]
		for i, r := range eligible {
			if bad[i] {
				states[eligibleRows[i]] = "ambiguous"
				continue
			}
			kept = append(kept, r)
			dst, _ := netip.ParsePrefix(r.Destination)
			routes = append(routes, dst)
		}
		eligible = kept
	}
	return
}

// A route lookup for an exclusion must find a covering non-tunnel route.
// For scoped system routing, no equally preferred or narrower path with
// another interface may send traffic outside the requested local network.
type nativeRoute struct {
	prefix netip.Prefix
	index  uint64
	metric uint64
}

func systemEgress(spec RuleSpec, dst netip.Prefix, routes []nativeRoute, ifaces []interfaceState) string {
	state, _ := resolveSystemEgress(spec, dst, routes, ifaces)
	return state
}
func resolveSystemEgress(spec RuleSpec, dst netip.Prefix, routes []nativeRoute, ifaces []interfaceState) (string, string) {
	var best nativeRoute
	ambiguous := false
	for _, r := range routes {
		if !r.prefix.IsValid() || r.prefix.Bits() > dst.Bits() || !r.prefix.Contains(dst.Addr()) {
			continue
		}
		if !best.prefix.IsValid() || r.prefix.Bits() > best.prefix.Bits() || r.prefix.Bits() == best.prefix.Bits() && r.metric < best.metric {
			best = r
			ambiguous = false
		} else if r.prefix.Bits() == best.prefix.Bits() && r.metric == best.metric && r.index != best.index {
			ambiguous = true
		}
	}
	if !best.prefix.IsValid() {
		return "route", ""
	}
	if ambiguous {
		return "ambiguous", ""
	}
	var iface *interfaceState
	for i := range ifaces {
		if ifaces[i].index == best.index {
			iface = &ifaces[i]
			break
		}
	}
	if iface == nil {
		return "interface", ""
	}
	scopeSpec := spec
	scopeSpec.Interface = iface.name
	if state := readyInterface(scopeSpec, dst, []interfaceState{*iface}); state != "" {
		return state, ""
	}
	for _, r := range routes {
		if !r.prefix.IsValid() || r.prefix.Bits() <= best.prefix.Bits() || !r.prefix.Overlaps(dst) {
			continue
		}
		if r.index == 0 || spec.LocalNetwork != "" && r.index != best.index {
			return "ambiguous", ""
		}
	}
	return "", iface.name
}

func pinPlan(normalized []RuleSpec, entries []entry) {
	// Store the full-profile slot and ranks before dropping unavailable
	// rows. Independent routes then retain their tables and priorities.
	var rowRanks [MaxRules]int
	for _, e := range entries {
		r := &normalized[e.Row]
		r.planSlot = uint8(e.Row + 1)
		r.planRanks[rowRanks[e.Row]] = uint8(e.Rank + 1)
		rowRanks[e.Row]++
	}
}
