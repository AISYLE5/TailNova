// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"fmt"
	"net/netip"
	"regexp"
	"strconv"
	"strings"
)

type selector struct {
	Dst   netip.Prefix
	Proto uint8
	Port  uint16
}

type entry struct {
	selector
	Device string
	Local  netip.Prefix
}

var (
	deviceName = regexp.MustCompile("^[A-Za-z][A-Za-z0-9_.-]{0,14}$")
	portNumber = regexp.MustCompile("^[1-9][0-9]{0,4}$")
	quad100    = netip.MustParseAddr("100.100.100.100")
	cgnat      = netip.MustParsePrefix("100.64.0.0/10")
)

func prefix(s string) (netip.Prefix, bool) {
	if !strings.Contains(s, "/") {
		s += "/32"
	}
	p, err := netip.ParsePrefix(s)
	return p, err == nil && p.Addr().Is4() && p == p.Masked() && p.Bits() != 0
}

// One destination, interface (optionally scoped to a local subnet), protocol
// and comma-separated port list per line. No shell syntax or implicit wildcard.
func parse(text string) ([]entry, error) {
	if len(text) > 4096 {
		return nil, fmt.Errorf("maximum 4096 bytes")
	}
	var out []entry
	paused := false
	count := 0
	for n, line := range strings.Split(text, "\n") {
		f := strings.Fields(line)
		if len(f) == 0 {
			continue
		}
		bad := func(reason string) ([]entry, error) { return nil, fmt.Errorf("line %d: %s", n+1, reason) }
		if n == 0 && len(f) == 1 && f[0] == "paused" {
			paused = true
			continue
		}
		disabled := f[0] == "off"
		if disabled {
			f = f[1:]
		}
		if len(f) != 4 {
			return bad("IPv4[/prefix] interface[@subnet] tcp|udp port[,port]")
		}
		dst, ok := prefix(f[0])
		if !ok || dst.Addr().IsUnspecified() || dst.Addr().IsLoopback() || dst.Addr().IsMulticast() {
			return bad("invalid IPv4 network")
		}
		dev, scope, scoped := strings.Cut(f[1], "@")
		if !deviceName.MatchString(dev) || dev == "lo" || strings.HasPrefix(dev, "tailscale") {
			return bad("invalid interface")
		}
		var local netip.Prefix
		if scoped {
			local, ok = prefix(scope)
			if !ok {
				return bad("invalid local network")
			}
		}
		proto := uint8(6)
		switch f[2] {
		case "tcp":
		case "udp":
			proto = 17
		default:
			return bad("expected tcp or udp")
		}
		for _, s := range strings.Split(f[3], ",") {
			port, err := strconv.ParseUint(s, 10, 16)
			if err != nil || !portNumber.MatchString(s) {
				return bad("port must be 1..65535")
			}
			if port == 53 && dst.Contains(quad100) {
				return bad("reserved for MagicDNS")
			}
			count++
			if count > 32 {
				return bad("maximum 32 port selectors")
			}
			if disabled {
				continue
			}
			for _, prev := range out {
				if prev.Dst.Overlaps(dst) && prev.Proto == proto && prev.Port == uint16(port) {
					return bad("overlapping destination and port")
				}
			}
			out = append(out, entry{selector{dst, proto, uint16(port)}, dev, local})
		}
	}
	if paused {
		return nil, nil
	}
	return out, nil
}

func editConfig(old string, args []string) (string, error) {
	if len(args) == 3 && args[2] != old {
		return "", fmt.Errorf("config-changed")
	}
	return strings.TrimSpace(args[1]), nil
}
