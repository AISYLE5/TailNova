// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"net/netip"
	"slices"
	"strings"
	"testing"
)

func spec(dst, dev, local, proto, ports string) RuleSpec {
	return RuleSpec{Enabled: true, Destination: dst, Interface: dev, LocalNetwork: local, Protocol: proto, Ports: ports, When: "core"}
}
func TestConfig(t *testing.T) {
	a := spec("192.168.1.0/24", "wlan0", "", "all", "*")
	b := spec("192.168.1.1", "tun0", "", "both", "443,80,80-82,81")
	c := spec("2001:db8::/64", "system", "fd00::/64", "icmp", "*")
	c.Name = "IPv6 测试"
	c.When = "exit"
	rules, entries, e := Normalize([]RuleSpec{a, b, c}, "android")
	if e != nil || len(entries) != 6 {
		t.Fatalf("%+v %v", entries, e)
	}
	if rules[1].Ports != "80-82,443" || rules[1].Destination != "192.168.1.1/32" {
		t.Fatal(rules)
	}
	// Prefix length is the first discriminator; protocol and range width
	// decide ordering only within the same destination prefix.
	if entries[0].Dst != netip.MustParsePrefix("2001:db8::/64") || entries[1].Dst.Bits() != 32 || entries[5].Dst.Bits() != 24 {
		t.Fatal(entries)
	}
	raw := ConfigJSON(rules)
	back, decoded, e := parseRules(raw, "android")
	if e != nil || ConfigJSON(back) != raw || !slices.Equal(decoded, entries) {
		t.Fatal(back, e)
	}
	for _, p := range []string{"0", "65536", "80-79", "*,80"} {
		if _, _, e := Normalize([]RuleSpec{spec("1.2.3.4", "wlan0", "", "tcp", p)}, "android"); e == nil {
			t.Fatal("invalid ports accepted", p)
		}
	}
	for _, dst := range []string{"::/0", "0.0.0.0/0", "192.168.1.5/24", "fd7a:115c:a1e0::/48", "::ffff:192.168.1.1", "127.0.0.1"} {
		if _, _, e := Normalize([]RuleSpec{spec(dst, "system", "", "all", "*")}, "android"); e == nil {
			t.Fatal("invalid destination accepted", dst)
		}
	}
	if _, _, e := Normalize([]RuleSpec{a, a}, "android"); e == nil {
		t.Fatal("accepted ambiguous overlap")
	}
	if _, _, e := Normalize([]RuleSpec{b}, "windows"); e == nil {
		t.Fatal("accepted unsupported Windows protocol")
	}
	if _, e := ParseRules(strings.Repeat(" ", MaxConfigBytes+1), "android"); e == nil {
		t.Fatal("accepted oversized config")
	}
	if _, e := ParseRules(`[{"unexpected":true}]`, "android"); e == nil {
		t.Fatal("accepted unknown field")
	}
}
func TestCGNAT(t *testing.T) {
	campus := spec("100.100.100.100", "wlan0", "10.252.0.0/15", "tcp", "80,443,801")
	if _, entries, e := Normalize([]RuleSpec{campus}, "android"); e != nil || len(entries) != 3 {
		t.Fatal(entries, e)
	}
	for _, r := range []RuleSpec{spec("100.100.100.100", "wlan0", "10.252.0.0/15", "tcp", "50-54"), spec("100.100.100.100", "system", "10.252.0.0/15", "tcp", "80"), spec("100.100.100.100", "wlan0", "", "tcp", "80"), spec("100.64.0.0/10", "wlan0", "10.252.0.0/15", "all", "*")} {
		if _, _, e := Normalize([]RuleSpec{r}, "android"); e == nil {
			t.Fatal("invalid CGNAT rule", r)
		}
	}
}
func TestDisabledRanksStable(t *testing.T) {
	first := spec("192.0.2.1", "wlan0", "", "tcp", "80")
	second := spec("198.51.100.1", "wlan0", "", "tcp", "80")
	_, both, err := Normalize([]RuleSpec{first, second}, "android")
	if err != nil {
		t.Fatal(err)
	}
	first.Enabled = false
	_, one, err := Normalize([]RuleSpec{first, second}, "android")
	if err != nil || len(one) != 1 || one[0].Rank != both[1].Rank || one[0].Slot != both[1].Slot {
		t.Fatal("toggle shifted independent selector", one, both, err)
	}
}

func TestRouteEventRelevant(t *testing.T) {
	rules := []RuleSpec{spec("192.0.2.0/24", "system", "", "all", "*"), spec("2001:db8::/32", "system", "", "all", "*")}
	rules[1].Enabled = false
	for _, v := range []struct {
		p    netip.Prefix
		want bool
	}{
		{netip.MustParsePrefix("192.0.2.1/32"), true}, {netip.MustParsePrefix("198.51.100.0/24"), false}, {netip.MustParsePrefix("0.0.0.0/0"), true}, {netip.MustParsePrefix("2001:db8::/64"), false}, {netip.Prefix{}, true},
	} {
		if got := RouteEventRelevant(rules, []netip.Prefix{v.p}); got != v.want {
			t.Fatal(v, got)
		}
	}
}
