// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"net"
	"net/netip"
	"sort"
	"strings"
	"syscall"
	"tailnova.local/daemon/route"
)

// After Android secure VPN and explicit network selection, before our core rules.
const policyPriorityBase = route.PolicyPriorityBase

type linkInfo struct {
	Name    string `json:"name"`
	Network string `json:"network"`
	Address string `json:"address"`
}
type policyRoute struct {
	index   uint32
	network netip.Prefix
	metric  uint32
}
type link struct {
	index, table uint32
	name         string
	ips          []netip.Prefix
	routes       []policyRoute
}
type policyEnvironment struct {
	Running, Exit, Managed bool
	Protected              []netip.Prefix
	Profile                string
	Session                string
	Live                   bool
	// Current takes a fresh authoritative snapshot while resolving policy.
	// Never used by the stopped-daemon command.
	Current func() policyEnvironment
	Commit  func(string, string, func() error) error
}

func blocked(e entry, env policyEnvironment) string {
	if !env.Running {
		return "stopped"
	}
	if env.Managed {
		return "managed"
	}
	if e.When == "exit" && !env.Exit {
		return "exit"
	}
	for _, p := range env.Protected {
		if p.Bits() > 0 && e.Dst.Overlaps(p) {
			// Deliberate narrow address collision exception on Android; it is
			// validated above and the return firewall is limited to established replies.
			if e.Dst.Overlaps(cgnat) && p.Overlaps(cgnat) && e.Local.IsValid() && e.Device != "system" && e.Port != 0 {
				continue
			}
			return "protected"
		}
	}
	return ""
}
func chooseLink(e entry, links []link, defaults map[bool]uint32) (link, string) {
	if e.Device == "system" {
		switch defaults[e.Dst.Addr().Is4()] {
		case 0:
			return link{}, "route"
		case route.AmbiguousDefault:
			return link{}, "ambiguous"
		}
	}
	var selected link
	best := -1
	reason := "interface"
	for _, l := range links {
		if e.Device != "system" && e.Device != l.name {
			continue
		}
		if e.Device == "system" && (l.table != defaults[e.Dst.Addr().Is4()] || strings.HasPrefix(l.name, "tun") || strings.HasPrefix(l.name, "wg")) {
			continue
		}
		if best < 0 && reason != "route" {
			reason = "network"
		}
		familyReady, scopeReady := false, !e.Local.IsValid()
		for _, p := range l.ips {
			if p.Addr().BitLen() == e.Dst.Addr().BitLen() {
				familyReady = true
			}
			if e.Local.IsValid() && e.Local.Contains(p.Addr()) {
				scopeReady = true
			}
		}
		if !familyReady || !scopeReady {
			continue
		}
		if best < 0 {
			reason = "route"
		}
		score := -1
		metric := ^uint32(0)
		for _, r := range l.routes {
			if r.network.Bits() <= e.Dst.Bits() && r.network.Overlaps(e.Dst) && (r.network.Bits() > score || r.network.Bits() == score && r.metric < metric) {
				score, metric = r.network.Bits(), r.metric
			}
		}
		// For each destination subprefix inspect the actually preferred
		// metric, rather than declaring a fallback THROW a conflict.
		for _, r := range l.routes {
			if r.index == l.index || r.network.Bits() < score || !r.network.Overlaps(e.Dst) {
				continue
			}
			if r.network.Bits() == score && r.metric > metric {
				continue
			}
			shadowed := false
			for _, q := range l.routes {
				if q.network == r.network && q.metric < r.metric {
					shadowed = true
					break
				}
			}
			if !shadowed {
				score = -1
				break
			}
		}
		if score < 0 || score < best {
			continue
		}
		if score == best {
			selected = link{}
			reason = "ambiguous"
			continue
		}
		selected, best, reason = l, score, "active"
	}
	return selected, reason
}
func planState(entries []entry, names string, res *result, env policyEnvironment) (map[rule]string, error) {
	want := make(map[rule]string)
	if len(entries) == 0 {
		return want, nil
	}
	if env.Running {
		ts, err := net.InterfaceByName("tailscale0")
		env.Running = err == nil && ts.Flags&net.FlagUp != 0
	}
	// Eligibility is independent of egress. Avoid route, address and RPDB
	// dumps altogether when every enabled rule is currently waiting.
	var ready, needsSystem bool
	var selected [MaxRules]link
	var states [MaxRules]string
	for _, e := range entries {
		state := blocked(e, env)
		states[e.Row] = state
		if state == "" {
			ready = true
			needsSystem = needsSystem || e.Device == "system"
		} else if res != nil {
			res.States[e.Row] = state
		}
	}
	if !ready {
		return want, nil
	}
	ids, err := route.Tables(names)
	if err != nil {
		return nil, err
	}
	msgs, err := dump(syscall.RTM_GETROUTE)
	if err != nil {
		return nil, err
	}
	routes := map[uint32][]policyRoute{}
	for _, m := range msgs {
		h := m.Data
		if m.Header.Type != syscall.RTM_NEWROUTE || len(h) < 12 {
			continue
		}
		if h[0] != syscall.AF_INET && h[0] != syscall.AF_INET6 {
			continue
		}
		a, e := attrs(m)
		if e != nil {
			return nil, e
		}
		id := table(h, a[syscall.RTA_TABLE])
		addr := netip.IPv4Unspecified()
		if h[0] == syscall.AF_INET6 {
			addr = netip.IPv6Unspecified()
		}
		if h[1] != 0 {
			var ok bool
			addr, ok = netip.AddrFromSlice(a[syscall.RTA_DST])
			if !ok {
				continue
			}
		}
		index := num(a[syscall.RTA_OIF])
		// Non-unicast, multipath and throw routes cannot establish an exact
		// physical egress for the entire selected destination.
		if h[7] != syscall.RTN_UNICAST || len(a[syscall.RTA_MULTIPATH]) != 0 {
			index = 0
		}
		routes[id] = append(routes[id], policyRoute{index, netip.PrefixFrom(addr, int(h[1])), num(a[syscall.RTA_PRIORITY])})
	}
	devices, err := net.Interfaces()
	if err != nil {
		return nil, err
	}
	var links []link
	for _, iface := range devices {
		id := ids[iface.Name]
		if id == 0 || iface.Flags&net.FlagUp == 0 || iface.Flags&net.FlagRunning == 0 || iface.Flags&net.FlagLoopback != 0 || strings.HasPrefix(iface.Name, "tailscale") || !deviceName.MatchString(iface.Name) {
			continue
		}
		l := link{index: uint32(iface.Index), table: id, name: iface.Name, routes: routes[id]}
		addrs, e := iface.Addrs()
		if e != nil {
			continue
		}
		for _, a := range addrs {
			if p, e := netip.ParsePrefix(a.String()); e == nil && p.Bits() > 0 && !p.Addr().IsLinkLocalUnicast() {
				l.ips = append(l.ips, p)
			}
		}
		links = append(links, l)
	}

	var defaults map[bool]uint32
	if needsSystem {
		defaults, err = systemDefaults(ids)
		if err != nil {
			return nil, err
		}
	}
	for _, e := range entries {
		// Selectors belonging to one row differ only in protocol/ports.
		// Resolve the physical egress once, not for every port range.
		if states[e.Row] == "" {
			selected[e.Row], states[e.Row] = chooseLink(e, links, defaults)
		}
		if res != nil {
			res.States[e.Row] = states[e.Row]
		}
		if states[e.Row] == "active" {
			l := selected[e.Row]
			want[rule{selector: e.selector, Table: l.table, Priority: policyPriorityBase + e.Rank}] = l.name
		}
	}
	return want, nil
}

func systemDefaults(ids map[string]uint32) (map[bool]uint32, error) {
	msgs, err := route.DumpRules()
	if err != nil {
		return nil, err
	}
	return route.DefaultTables(msgs, ids)
}

// Editor-only interface listing. Does not read routing tables or touch kernel policy.
func policyLinks() []linkInfo {
	ifaces, _ := net.Interfaces()
	var out []linkInfo
	for _, iface := range ifaces {
		if iface.Flags&net.FlagUp == 0 || iface.Flags&net.FlagLoopback != 0 || strings.HasPrefix(iface.Name, "tailscale") || !deviceName.MatchString(iface.Name) {
			continue
		}
		addrs, _ := iface.Addrs()
		for _, a := range addrs {
			if p, e := netip.ParsePrefix(a.String()); e == nil && p.Bits() > 0 && !p.Addr().IsLinkLocalUnicast() {
				out = append(out, linkInfo{iface.Name, p.Masked().String(), p.Addr().String()})
			}
		}
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Name != out[j].Name {
			return out[i].Name < out[j].Name
		}
		return out[i].Address < out[j].Address
	})
	return out
}
