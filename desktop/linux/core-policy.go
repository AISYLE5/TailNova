// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"errors"
	"fmt"
	"net"
	"net/netip"
	"syscall"

	"github.com/tailscale/netlink"
)

// Only locally generated, validated traffic may go before Tailscale table 52.
const policyPriorityBase = 5300 - MaxSelectors
const firstTable = 42100
const routeMetric = 0x544e

// Fixed interfaces use one tagged, destination-limited route per selector
// group. Never alter a pre-existing route belonging to another application.
func routeFor(e entry, table int, routes []netlink.Route) (netlink.Route, error) {
	iface, err := net.InterfaceByName(e.Device)
	if err != nil {
		return netlink.Route{}, err
	}
	best, metric := -1, 0
	var result netlink.Route
	for _, r := range routes {
		if r.Table != syscall.RT_TABLE_MAIN || r.LinkIndex != iface.Index || r.Family != map[bool]int{true: netlink.FAMILY_V4, false: netlink.FAMILY_V6}[e.Dst.Addr().Is4()] || r.Type != syscall.RTN_UNICAST || len(r.MultiPath) != 0 {
			continue
		}
		bits := 0
		if r.Dst != nil {
			bits, _ = r.Dst.Mask.Size()
			if bits > e.Dst.Bits() || !r.Dst.Contains(net.IP(e.Dst.Addr().AsSlice())) {
				continue
			}
		}
		if bits < best || bits == best && r.Priority >= metric {
			continue
		}
		best, metric = bits, r.Priority
		result = netlink.Route{Table: table, LinkIndex: iface.Index, Protocol: owner, Scope: r.Scope, Type: syscall.RTN_UNICAST, Priority: routeMetric, Gw: r.Gw, Src: r.Src,
			Dst: &net.IPNet{IP: net.IP(e.Dst.Addr().AsSlice()), Mask: net.CIDRMask(e.Dst.Bits(), e.Dst.Addr().BitLen())}}
	}
	if best < 0 {
		return result, fmt.Errorf("no route for %s on %s", e.Dst, e.Device)
	}
	for _, r := range routes {
		if r.Table != syscall.RT_TABLE_MAIN || r.Family != map[bool]int{true: netlink.FAMILY_V4, false: netlink.FAMILY_V6}[e.Dst.Addr().Is4()] || r.Dst == nil {
			continue
		}
		bits, _ := r.Dst.Mask.Size()
		if bits <= best {
			continue
		}
		addr, valid := netip.AddrFromSlice(r.Dst.IP)
		if !valid || !r.Dst.Contains(net.IP(e.Dst.Addr().AsSlice())) && !e.Dst.Contains(addr.Unmap()) {
			continue
		}
		// Do not replace a set of different next hops or terminal routes by
		// a single destination-wide synthesized route.
		if r.Type != syscall.RTN_UNICAST || len(r.MultiPath) != 0 || (r.LinkIndex == iface.Index && (!r.Gw.Equal(result.Gw) || !r.Src.Equal(result.Src) || r.Scope != result.Scope)) {
			return netlink.Route{}, fmt.Errorf("more-specific route conflicts with %s on %s", e.Dst, e.Device)
		}
	}
	return result, nil
}

// Missing physical routing is a waiting condition of that row, not an
// application failure for the other independent rules.
func newRouteReadiness(ifaces []interfaceState) func(RuleSpec, netip.Prefix) (string, string) {
	routes, err := netlink.RouteListFiltered(netlink.FAMILY_ALL, &netlink.Route{Table: syscall.RT_TABLE_MAIN}, netlink.RT_FILTER_TABLE)
	return func(spec RuleSpec, dst netip.Prefix) (string, string) {
		if err != nil {
			return "route", ""
		}
		if spec.Interface != "system" {
			if _, e := routeFor(entry{selector: selector{Dst: dst}, Device: spec.Interface}, firstTable, routes); e != nil {
				return "route", ""
			}
			return "", spec.Interface
		}
		var candidates []nativeRoute
		family := map[bool]int{true: netlink.FAMILY_V4, false: netlink.FAMILY_V6}[dst.Addr().Is4()]
		for _, r := range routes {
			if r.Table != syscall.RT_TABLE_MAIN || r.Family != family {
				continue
			}
			// A non-unicast or multipath winner deliberately fails closed.
			addr := netip.IPv4Unspecified()
			if !dst.Addr().Is4() {
				addr = netip.IPv6Unspecified()
			}
			bits := 0
			if r.Dst != nil {
				a, ok := netip.AddrFromSlice(r.Dst.IP)
				if !ok {
					continue
				}
				addr = a.Unmap()
				bits, _ = r.Dst.Mask.Size()
			}
			index := uint64(r.LinkIndex)
			if r.Type != syscall.RTN_UNICAST || len(r.MultiPath) != 0 {
				index = 0
			}
			candidates = append(candidates, nativeRoute{prefix: netip.PrefixFrom(addr, bits), index: index, metric: uint64(r.Priority)})
		}
		reason, device := resolveSystemEgress(spec, dst, candidates, ifaces)
		if reason == "" && spec.LocalNetwork != "" {
			if _, e := routeFor(entry{selector: selector{Dst: dst}, Device: device}, firstTable, routes); e != nil {
				return "route", ""
			}
		}
		return reason, device
	}
}

func Apply(rows []RuleSpec) (err error) {
	_, entries, err := Normalize(rows, "linux")
	if err != nil {
		return err
	}
	have, foreign, err := ownedAndForeign()
	if err != nil {
		return err
	}
	want := map[rule]bool{}
	planned := map[int]netlink.Route{}
	existing := map[int][]netlink.Route{}
	occupied := map[int]bool{}
	routes, err := netlink.RouteListFiltered(netlink.FAMILY_ALL, &netlink.Route{Table: syscall.RT_TABLE_UNSPEC}, netlink.RT_FILTER_TABLE)
	if err != nil {
		return err
	}
	for _, r := range routes {
		if r.Table < firstTable || r.Table >= firstTable+32 {
			continue
		}
		if r.Protocol != owner || r.Priority != routeMetric || r.Dst == nil || r.Type != syscall.RTN_UNICAST {
			occupied[r.Table] = true
			continue
		}
		existing[r.Table] = append(existing[r.Table], r)
	}
	for _, e := range entries {
		table := syscall.RT_TABLE_MAIN
		if e.Device != "system" {
			table = firstTable + e.Slot
			if occupied[table] {
				return fmt.Errorf("policy table %d already in use", table)
			}
			if _, ok := planned[table]; !ok {
				r, err := routeFor(e, table, routes)
				if err != nil {
					return err
				}
				planned[table] = r
			}
		}
		r := rule{selector: e.selector, Table: uint32(table), Priority: policyPriorityBase + e.Rank}
		if foreign[r.slot()] {
			return fmt.Errorf("policy priority %d already in use", r.Priority)
		}
		want[r] = true
	}
	for r := range have {
		table := int(r.Table)
		if table != syscall.RT_TABLE_MAIN && (table < firstTable || table >= firstTable+32) {
			continue
		}
		if want[r] && (table == syscall.RT_TABLE_MAIN || len(existing[table]) == 1 && planned[table].Equal(existing[table][0])) {
			continue
		}
		if err := r.change(false); err != nil && !errors.Is(err, syscall.ENOENT) {
			return err
		}
		delete(have, r)
	}
	for table, installed := range existing {
		// Even if a third party occupies our table, remove only our tagged
		// entries during cleanup. Never forget duplicates or delete foreign
		// routes. An ambiguous table was rejected above for active rules.
		if len(installed) == 1 && installed[0].Equal(planned[table]) {
			delete(planned, table)
			continue
		}
		for _, r := range installed {
			if err := netlink.RouteDel(&r); err != nil && !errors.Is(err, syscall.ENOENT) && !errors.Is(err, syscall.ESRCH) {
				return err
			}
		}
	}
	for _, r := range planned {
		if err := netlink.RouteAdd(&r); err != nil {
			return err
		}
	}
	if len(planned) > 0 {
		check, err := netlink.RouteListFiltered(netlink.FAMILY_ALL, &netlink.Route{Table: syscall.RT_TABLE_UNSPEC}, netlink.RT_FILTER_TABLE)
		if err != nil {
			return err
		}
		for table, want := range planned {
			count := 0
			valid := false
			for _, actual := range check {
				if actual.Table == table {
					count++
					valid = valid || actual.Equal(want)
				}
			}
			if count != 1 || !valid {
				return fmt.Errorf("kernel did not confirm exact policy table %d", table)
			}
		}
	}
	for r := range want {
		if have[r] {
			continue
		}
		if err := r.change(true); err != nil {
			return err
		}
		check, err := owned()
		if err != nil || !check[r] {
			return errors.Join(errors.New("kernel did not confirm selector"), err, r.change(false))
		}
	}
	return nil
}
