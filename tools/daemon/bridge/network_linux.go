// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"fmt"
	"net"
	"net/netip"
	"os"
	"strconv"
	"strings"
	"syscall"
)

// Optional hint for the local subnet field. Never applied automatically.
func wifiSubnet() string {
	iface, err := net.InterfaceByName("wlan0")
	if err != nil || iface.Flags&net.FlagRunning == 0 {
		return ""
	}
	addrs, err := iface.Addrs()
	if err != nil {
		return ""
	}
	for _, a := range addrs {
		p, err := netip.ParsePrefix(a.String())
		if err == nil && p.Addr().Is4() && p.Bits() > 0 {
			return p.Masked().String()
		}
	}
	return ""
}

// netd records the live interface -> table mapping here. Do not infer a
// table from a previous connection or fall back to main/the cellular default.
func plan(entries []entry, names string) (map[rule]string, error) {
	want := make(map[rule]string)
	if len(entries) == 0 {
		return want, nil
	}
	ts, err := net.InterfaceByName("tailscale0")
	if err != nil || ts.Flags&net.FlagUp == 0 {
		return want, nil
	}
	data, err := os.ReadFile(names)
	if err != nil {
		return nil, err
	}
	ids := map[string]uint32{}
	for _, line := range strings.Split(string(data), "\n") {
		f := strings.Fields(line)
		if len(f) != 2 {
			continue
		}
		id, err := strconv.ParseUint(f[0], 10, 32)
		if err == nil && id >= 1000 && id < 1000000000 {
			ids[f[1]] = uint32(id)
		}
	}
	msgs, err := dump(syscall.RTM_GETROUTE)
	if err != nil {
		return nil, err
	}
	type route struct {
		index   uint32
		network netip.Prefix
	}
	routes := map[uint32][]route{}
	for _, m := range msgs {
		h := m.Data
		if m.Header.Type != syscall.RTM_NEWROUTE || len(h) < 12 || h[0] != syscall.AF_INET || h[7] != syscall.RTN_UNICAST {
			continue
		}
		a, err := attrs(m)
		if err != nil {
			return nil, err
		}
		id := table(h, a[syscall.RTA_TABLE])
		addr := netip.IPv4Unspecified()
		if h[1] != 0 {
			addr, _ = netip.AddrFromSlice(a[syscall.RTA_DST])
		}
		routes[id] = append(routes[id], route{num(a[syscall.RTA_OIF]), netip.PrefixFrom(addr, int(h[1]))})
	}
	// A port list expands to multiple entries on the same interface. Share
	// one snapshot only for this reconciliation, including negative lookups.
	type link struct {
		index uint32
		ips   []netip.Addr
	}
	links := make(map[string]link)
	for _, e := range entries {
		id := ids[e.Device]
		if id == 0 {
			continue
		}
		current, seen := links[e.Device]
		if !seen {
			iface, err := net.InterfaceByName(e.Device)
			if err == nil && iface.Flags&net.FlagUp != 0 && iface.Flags&net.FlagRunning != 0 {
				addrs, err := iface.Addrs()
				if err != nil {
					return nil, err
				}
				current.index = uint32(iface.Index)
				for _, a := range addrs {
					if p, err := netip.ParsePrefix(a.String()); err == nil && p.Addr().Is4() {
						current.ips = append(current.ips, p.Addr())
					}
				}
			}
			links[e.Device] = current
		}
		ready := false
		for _, ip := range current.ips {
			if !e.Local.IsValid() || e.Local.Contains(ip) {
				ready = true
				break
			}
		}
		if !ready {
			continue
		}
		covered := false
		for _, r := range routes[id] {
			if !r.network.Overlaps(e.Dst) {
				continue
			}
			if r.index != current.index {
				return nil, fmt.Errorf("table %d has conflicting routes", id)
			}
			if r.network.Bits() <= e.Dst.Bits() {
				covered = true
			}
		}
		if covered {
			want[rule{e.selector, id}] = e.Device
		}
	}
	return want, nil
}
