// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"fmt"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
)

func TestLinkSelection(t *testing.T) {
	p := netip.MustParsePrefix
	wifi := link{index: 1, table: 2024, name: "wlan0", ips: []netip.Prefix{p("192.168.1.8/24"), p("fd00::8/64")}, routes: []policyRoute{{1, p("192.168.1.0/24"), 0}, {1, p("fd00::/64"), 0}}}
	cell := link{index: 2, table: 2025, name: "rmnet0", ips: []netip.Prefix{p("10.20.0.8/24")}, routes: []policyRoute{{2, p("0.0.0.0/0"), 0}}}
	for _, test := range []struct {
		dst   string
		local netip.Prefix
		table uint32
		index uint32
		state string
	}{
		{"192.168.1.55/32", netip.Prefix{}, 2024, 1, "active"},
		{"192.168.1.55/32", netip.Prefix{}, 2025, 2, "active"},
		{"192.168.1.55/32", netip.Prefix{}, 0, 0, "route"},
		{"192.168.1.55/32", p("192.168.1.0/24"), 2025, 0, "network"},
		{"fd00::42/128", netip.Prefix{}, 2024, 1, "active"},
	} {
		e := entry{selector: selector{Dst: p(test.dst)}, Device: "system", Local: test.local}
		l, state := chooseLink(e, []link{cell, wifi}, map[bool]uint32{e.Dst.Addr().Is4(): test.table})
		if state != test.state || l.index != test.index {
			t.Fatal(test, l, state)
		}
	}
	if _, state := chooseLink(entry{selector: selector{Dst: p("192.168.1.55/32")}, Device: "system"}, []link{wifi, wifi}, map[bool]uint32{true: 2024}); state != "ambiguous" {
		t.Fatal(state)
	}
}

// Exact round trips also cover the optional protocol/port attributes and IPv6.
func TestPolicyRuleOwnership(t *testing.T) {
	p := netip.MustParsePrefix
	for _, selector := range []selector{{Dst: p("10.0.0.0/24")}, {Dst: p("10.0.0.1/32"), Proto: 6}, {Dst: p("fd00::/64"), Proto: 17, Port: 443, EndPort: 445}} {
		r := rule{selector: selector, Table: 2024, Priority: policyPriorityBase + 2}
		msgs, err := syscall.ParseNetlinkMessage(r.message(true))
		if err != nil || len(msgs) != 1 {
			t.Fatal(err)
		}
		other := msgs[0]
		other.Data = append([]byte(nil), other.Data...)
		a, err := attrs(other)
		if err != nil {
			t.Fatal(err)
		}
		a[fraProtocol][0] = 99
		have, foreign, err := decodeOwnedRules(append(msgs, other))
		if err != nil || len(have) != 1 || !have[r] || !foreign[r.slot()] {
			t.Fatal(r, have, foreign, err)
		}
	}
}

func TestPolicyCacheRequiresMatchingOwnedState(t *testing.T) {
	r := rule{selector: selector{Dst: netip.MustParsePrefix("100.64.0.0/10"), Proto: 6, Port: 443, EndPort: 443}, Table: 2024, Priority: policyPriorityBase}
	want := map[rule]string{r: "wlan0"}
	have := map[rule]bool{r: true}
	cache := policyCache{valid: true, want: want}
	if !cache.unchanged(want, have) || cache.unchanged(want, nil) || cache.unchanged(map[rule]string{r: "rmnet0"}, have) || cache.unchanged(nil, have) {
		t.Fatal("cache did not compare owned rules")
	}
	cache.valid = false
	if cache.unchanged(want, have) {
		t.Fatal("invalid cache reused")
	}
}

// Requires an explicitly isolated, disposable Android network namespace.
// Never run this test against real networking.
func TestPolicy(t *testing.T) {
	if os.Getenv("TN_NETNS") != "1" {
		t.Skip("requires isolated Android network namespace")
	}
	initNS, e := os.Readlink("/proc/1/ns/net")
	if e != nil {
		t.Fatal(e)
	}
	selfNS, e := os.Readlink("/proc/self/ns/net")
	if e != nil || initNS == selfNS {
		t.Fatal("not isolated")
	}
	sh := func(cmd string) string {
		f := strings.Fields(cmd)
		b, e := exec.Command(f[0], f[1:]...).CombinedOutput()
		if e != nil {
			t.Fatalf("%s: %s: %v", cmd, b, e)
		}
		return string(b)
	}
	dir := os.Getenv("TN_TEST_DIR")
	if dir == "" {
		t.Fatal("set TN_TEST_DIR")
	}
	names := filepath.Join(dir, "rt_tables")
	if e := os.WriteFile(names, []byte("2024 wlan0\n2025 tun0\n"), 0600); e != nil {
		t.Fatal(e)
	}
	for _, cmd := range []string{
		"ip link set lo up", "ip link add tailscale0 type dummy", "ip link set tailscale0 up", "ip addr add 100.88.0.1/32 dev tailscale0", "ip route add 100.64.0.0/10 dev tailscale0 table 52", "ip rule add pref 18200 to 100.64.0.0/10 lookup 52",
		"ip link add wlan0 type dummy", "ip link set wlan0 up", "ip addr add 10.252.2.3/15 dev wlan0", "ip route add default dev wlan0 table 2024",
		"ip link add tun0 type dummy", "ip link set tun0 up", "ip addr add 10.0.0.5/32 dev tun0", "ip route add 100.80.0.0/16 dev tun0 table 2025",
		"ip rule add pref 18163 to 192.0.2.1 lookup 52", "iptables -N ts-input", "iptables -A ts-input -s 100.64.0.0/10 ! -i tailscale0 -j DROP",
	} {
		sh(cmd)
	}
	// The tunnel exists, but an exit-only policy cannot be active. A missing
	// route-table file must not be read until the policy becomes eligible.
	waiting := spec("192.0.2.0/24", "system", "", "tcp", "80,443")
	waiting.When = "exit"
	_, selectors, err := Normalize([]RuleSpec{waiting}, "android")
	if err != nil {
		t.Fatal(err)
	}
	report := result{States: make([]string, 1)}
	want, err := planState(selectors, names+".missing", &report, policyEnvironment{Running: true})
	if err != nil || len(want) != 0 || report.States[0] != "exit" {
		t.Fatal(want, report, err)
	}
	const session = "0123456789abcdef0123456789abcdef"
	run := func(args ...string) result {
		t.Helper()
		if args[0] == "set" {
			old, err := read(scopedPolicyPath(dir, "fixture"))
			if err != nil {
				t.Fatal(err)
			}
			args = append(args, old, "fixture", session)
		}
		res, err := runWithEnvironment(dir, names, args, nil, policyEnvironment{Running: true, Exit: true, Profile: "fixture", Session: session, Live: true})
		if err != nil {
			t.Fatal(err)
		}
		return res
	}
	checkOwned := func(count int) {
		t.Helper()
		have, err := owned()
		if err != nil || len(have) != count {
			t.Fatal(have, err)
		}
	}
	a := spec("100.100.100.100", "wlan0", "10.252.0.0/15", "tcp", "80,443,801")
	b := spec("100.80.0.0/16", "tun0", "10.0.0.5/32", "udp", "5353")
	apply := func(rows []RuleSpec, wantRules, wantSelectors int) {
		res := run("set", ConfigJSON(rows))
		if res.Active != wantRules {
			t.Fatal(res)
		}
		checkOwned(wantSelectors)
		chain := sh("iptables -S ts-input")
		if strings.Count(chain, tag) != wantSelectors || !strings.Contains(chain, "-j DROP") {
			t.Fatal(chain)
		}
	}
	apply([]RuleSpec{a, b}, 2, 4)
	a.Enabled = false
	apply([]RuleSpec{a, b}, 1, 1)
	a.Enabled = true
	apply([]RuleSpec{a, b}, 2, 4)
	sh("ip link set wlan0 down")
	run("sync")
	checkOwned(1)
	sh("ip link set wlan0 up")
	sh("ip route replace default dev wlan0 table 2024")
	run("sync")
	checkOwned(4)
	run("clear")
	checkOwned(0)
	if strings.Contains(sh("iptables -S ts-input"), tag) || !strings.Contains(sh("ip rule show"), "18163:") {
		t.Fatal("cleanup retained bypass firewall rule or removed foreign rule")
	}
}

func TestPolicyProfileScope(t *testing.T) {
	dir := t.TempDir()
	const session = "0123456789abcdef0123456789abcdef"
	live := policyEnvironment{Live: true, Profile: "profile-A", Session: session}
	if scope, err := policyScope(dir, live); err != nil || scope != live.Profile {
		t.Fatal(scope, err)
	}
	v, err := runWithEnvironment(dir, "", []string{"show"}, nil, policyEnvironment{})
	if err != nil || v.Scope != live.Profile || v.Config != "" || !v.ReadOnly {
		t.Fatal(v, err)
	}
	next := ConfigJSON([]RuleSpec{spec("192.0.2.1", "system", "", "all", "*")})
	if _, _, err := editConfig("", next, v.Config); err != nil {
		t.Fatal("first edit rejected", err)
	}
	if _, _, err := editConfig(next, "[]", v.Config); err == nil {
		t.Fatal("stale configuration accepted")
	}
	if err := writeAtomic(scopedPolicyPath(dir, live.Profile), next, true); err != nil {
		t.Fatal(err)
	}
	for _, test := range []struct {
		env              policyEnvironment
		profile, session string
	}{
		{policyEnvironment{}, live.Profile, session},
		{live, live.Profile, "fedcba9876543210fedcba9876543210"},
		{live, "profile-B", session},
	} {
		if _, err := runWithEnvironment(dir, "", []string{"set", "[]", next, test.profile, test.session}, nil, test.env); err == nil {
			t.Fatal("unbound edit accepted", test)
		}
	}
	live.Profile = "profile-B"
	if _, err := policyScope(dir, live); err != nil {
		t.Fatal(err)
	}
	v, err = runWithEnvironment(dir, "", []string{"show"}, nil, policyEnvironment{})
	if err != nil || v.Scope != "profile-B" || v.Config != "" {
		t.Fatal("profile configuration leaked", v, err)
	}

}
func TestPolicyEnvironmentComparison(t *testing.T) {
	a := policyEnvironment{Live: true, Profile: "a", Running: true, Protected: []netip.Prefix{netip.MustParsePrefix("10.1.0.0/16"), netip.MustParsePrefix("10.2.0.0/16")}}
	b := a
	b.Protected = []netip.Prefix{a.Protected[1], a.Protected[0], a.Protected[1]}
	c := policyCache{valid: true}
	c.saveEnvironment(a)
	if !c.sameEnvironment(b) {
		t.Fatal("peer event reorder must not rescan")
	}
	b.Profile = "b"
	if c.sameEnvironment(b) {
		t.Fatal("profile switch skipped")
	}
}

func TestPolicyTerminalAndThrowRoute(t *testing.T) {
	p := netip.MustParsePrefix
	e := entry{selector: selector{Dst: p("192.0.2.0/24")}, Device: "system"}
	l := link{index: 1, table: 2024, name: "wlan0", ips: []netip.Prefix{p("10.10.0.1/24")}}
	defaultRoute := p("0.0.0.0/0")
	for _, test := range []struct {
		routes []policyRoute
		want   string
	}{
		{[]policyRoute{{1, defaultRoute, 0}, {0, p("192.0.2.128/25"), 0}}, "route"},
		{[]policyRoute{{1, defaultRoute, 0}, {0, defaultRoute, 100000}}, "active"},
		{[]policyRoute{{1, defaultRoute, 100}, {0, defaultRoute, 10}}, "route"},
		{[]policyRoute{{0, defaultRoute, 0}, {1, e.Dst, 0}}, "active"},
	} {
		l.routes = test.routes
		if _, state := chooseLink(e, []link{l}, map[bool]uint32{true: 2024}); state != test.want {
			t.Fatal(test, state)
		}
	}
}

func TestPolicyFirewallOrderingAndMissing(t *testing.T) {
	r := rule{selector: selector{Dst: netip.MustParsePrefix("100.64.0.0/10"), Proto: 6, Port: 443, EndPort: 443}}
	spec := exception(r, "wlan0")
	want := map[string]bool{spec: true}
	drop := "-A ts-input -s 100.64.0.0/10 -j DROP\n"
	line := "-A ts-input " + spec + "\n"
	stale, missing := reconcileExceptionList(drop+line, want)
	if len(stale) != 1 || !missing[spec] {
		t.Fatal("misordered exception was accepted", stale, missing)
	}
	stale, missing = reconcileExceptionList(line+drop+line, want)
	if len(stale) != 1 || len(missing) != 0 {
		t.Fatal("duplicate exception not identified", stale, missing)
	}
	stale, missing = reconcileExceptionList(line+drop, want)
	if len(stale) != 0 || len(missing) != 0 {
		t.Fatal("valid verified exception was modified", stale, missing)
	}
}

func TestPolicyAppliedSnapshotBroadcast(t *testing.T) {
	var state bypassState
	one, two := state.watch(), state.watch()
	v := result{Scope: "A", Session: "session", Config: "[]", States: []string{"active"}, Active: 1}
	first := state.publish(v, nil)
	for _, c := range []<-chan struct{}{one, two} {
		select {
		case <-c:
		default:
			t.Fatal("watcher missed applied change")
		}
	}
	next := state.watch()
	if got := state.publish(v, nil); got.Generation != first.Generation {
		t.Fatal("identical state published a new generation")
	}
	select {
	case <-next:
		t.Fatal("identical state woke watcher")
	default:
	}
	failed := state.publish(v, fmt.Errorf("simulated route loss"))
	if failed.Generation == first.Generation || failed.States[0] != "error" || failed.Active != 0 {
		t.Fatal(failed)
	}
	select {
	case <-next:
	default:
		t.Fatal("application failure did not wake watcher")
	}
}
