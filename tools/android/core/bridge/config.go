// SPDX-License-Identifier: BSD-3-Clause
// Shared typed bypass policy. Copied verbatim into desktop private cores.
package bridge

import (
	"encoding/json"
	"fmt"
	"io"
	"net/netip"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"
)

const MaxRules = 32
const MaxSelectors = 64
const MaxConfigBytes = 7800

type RuleSpec struct {
	Name         string `json:"name"`
	Enabled      bool   `json:"enabled"`
	Destination  string `json:"destination"`
	Interface    string `json:"interface"`
	LocalNetwork string `json:"localNetwork"`
	Protocol     string `json:"protocol"`
	Ports        string `json:"ports"`
	When         string `json:"when"`
	// Internal, never serialized: retain full-profile selector rank and row slot
	// across eligibility changes (e.g. one interface disappearing).
	planSlot  uint8
	planRanks [MaxSelectors]uint8
}
type selector struct {
	Dst           netip.Prefix
	Proto         uint8
	Port, EndPort uint16
}
type entry struct {
	selector
	Device string
	Local  netip.Prefix
	When   string
	Row    int
	Slot   int
	Rank   uint32
}
type portRange struct{ first, last uint16 }

var (
	deviceName = regexp.MustCompile("^[A-Za-z][A-Za-z0-9_.-]{0,14}$")
	portNumber = regexp.MustCompile("^[1-9][0-9]{0,4}$")
	quad100    = netip.MustParseAddr("100.100.100.100")
	cgnat      = netip.MustParsePrefix("100.64.0.0/10")
	tailnet6   = netip.MustParsePrefix("fd7a:115c:a1e0::/48")
	reserved   = []netip.Prefix{
		netip.MustParsePrefix("0.0.0.0/8"), netip.MustParsePrefix("127.0.0.0/8"), netip.MustParsePrefix("169.254.0.0/16"),
		netip.MustParsePrefix("224.0.0.0/4"), netip.MustParsePrefix("240.0.0.0/4"), netip.MustParsePrefix("::/128"),
		netip.MustParsePrefix("::1/128"), netip.MustParsePrefix("::ffff:0:0/96"), netip.MustParsePrefix("fe80::/10"), netip.MustParsePrefix("ff00::/8"), tailnet6,
	}
)

func prefix(s string) (netip.Prefix, bool) {
	s = strings.TrimSpace(s)
	if !strings.Contains(s, "/") {
		a, err := netip.ParseAddr(s)
		if err != nil || a.Zone() != "" || a.Is4In6() {
			return netip.Prefix{}, false
		}
		return netip.PrefixFrom(a, a.BitLen()), true
	}
	p, err := netip.ParsePrefix(s)
	return p, err == nil && p.Bits() > 0 && p == p.Masked() && !p.Addr().Is4In6() && p.Addr().Zone() == ""
}
func parsePorts(text string) ([]portRange, string, error) {
	text = strings.TrimSpace(strings.ReplaceAll(text, "，", ","))
	if text == "*" {
		return []portRange{{0, 0}}, "*", nil
	}
	var ranges []portRange
	for _, piece := range strings.Split(text, ",") {
		a, b, rangeSet := strings.Cut(strings.TrimSpace(piece), "-")
		if !rangeSet {
			b = a
		}
		a, b = strings.TrimSpace(a), strings.TrimSpace(b)
		x, e1 := strconv.ParseUint(a, 10, 16)
		y, e2 := strconv.ParseUint(b, 10, 16)
		if e1 != nil || e2 != nil || !portNumber.MatchString(a) || !portNumber.MatchString(b) || x > y {
			return nil, "", fmt.Errorf("expected ports 1..65535 or ranges")
		}
		ranges = append(ranges, portRange{uint16(x), uint16(y)})
		if len(ranges) > 32 {
			return nil, "", fmt.Errorf("at most 32 port ranges")
		}
	}
	sort.Slice(ranges, func(i, j int) bool {
		return ranges[i].first < ranges[j].first || ranges[i].first == ranges[j].first && ranges[i].last < ranges[j].last
	})
	merged := ranges[:0]
	for _, p := range ranges {
		if n := len(merged); n > 0 && uint32(p.first) <= uint32(merged[n-1].last)+1 {
			merged[n-1].last = max(merged[n-1].last, p.last)
		} else {
			merged = append(merged, p)
		}
	}
	var tokens []string
	for _, p := range merged {
		t := strconv.Itoa(int(p.first))
		if p.last != p.first {
			t += "-" + strconv.Itoa(int(p.last))
		}
		tokens = append(tokens, t)
	}
	return merged, strings.Join(tokens, ","), nil
}

func overlap(a, b selector) bool {
	return a.Dst.Overlaps(b.Dst) && (a.Proto == 0 || b.Proto == 0 || a.Proto == b.Proto) &&
		(a.Port == 0 || b.Port == 0 || a.Port <= b.EndPort && b.Port <= a.EndPort)
}
func width(s selector) uint32 {
	if s.Port == 0 {
		return 65536
	}
	return uint32(s.EndPort) - uint32(s.Port) + 1
}
func priorityCmp(a, b selector) int {
	if a.Dst.Bits() != b.Dst.Bits() {
		return b.Dst.Bits() - a.Dst.Bits()
	}
	if a.Proto == 0 && b.Proto != 0 {
		return 1
	}
	if b.Proto == 0 && a.Proto != 0 {
		return -1
	}
	return int(width(a)) - int(width(b))
}

// Normalize validates disabled rows too; only enabled rows participate in overlap
// precedence. The API returns canonical JSON objects, not encoded CLI strings.
func Normalize(rules []RuleSpec, platform string) ([]RuleSpec, []entry, error) {
	if len(rules) > MaxRules {
		return nil, nil, fmt.Errorf("at most %d rules", MaxRules)
	}
	result := make([]RuleSpec, 0, len(rules))
	var entries, allEntries []entry
	for i, r := range rules {
		fail := func(reason string) ([]RuleSpec, []entry, error) {
			return nil, nil, fmt.Errorf("rule %d: %s", i+1, reason)
		}
		r.Name = strings.TrimSpace(r.Name)
		r.Interface = strings.TrimSpace(r.Interface)
		if !utf8.ValidString(r.Name) || utf8.RuneCountInString(r.Name) > 32 || strings.IndexFunc(r.Name, unicode.IsControl) >= 0 {
			return fail("invalid name (maximum 32 characters)")
		}
		dst, ok := prefix(r.Destination)
		if !ok {
			return fail("expected non-default canonical IP address or CIDR")
		}
		r.Destination = dst.String()
		for _, p := range reserved {
			if dst.Overlaps(p) {
				return fail("reserved destination")
			}
		}
		if r.Interface != "system" {
			if r.Interface == "" || strings.IndexFunc(r.Interface, unicode.IsControl) >= 0 || len(r.Interface) > 128 || strings.EqualFold(r.Interface, "lo") || strings.HasPrefix(strings.ToLower(r.Interface), "tailscale") || strings.HasPrefix(strings.ToLower(r.Interface), "tailnova") {
				return fail("invalid interface")
			}
			if platform != "windows" && !deviceName.MatchString(r.Interface) {
				return fail("invalid interface")
			}
		}
		var local netip.Prefix
		if strings.TrimSpace(r.LocalNetwork) != "" {
			local, ok = prefix(r.LocalNetwork)
			if !ok {
				return fail("invalid local network")
			}
			r.LocalNetwork = local.String()
		} else {
			r.LocalNetwork = ""
		}
		if r.When != "core" && r.When != "exit" {
			return fail("expected core or exit activation")
		}
		var protos []uint8
		switch r.Protocol {
		case "all":
			protos = []uint8{0}
		case "tcp":
			protos = []uint8{6}
		case "udp":
			protos = []uint8{17}
		case "both":
			protos = []uint8{6, 17}
		case "icmp":
			if dst.Addr().Is4() {
				protos = []uint8{1}
			} else {
				protos = []uint8{58}
			}
		default:
			return fail("invalid protocol")
		}
		ports, canonical, err := parsePorts(r.Ports)
		if err != nil {
			return fail(err.Error())
		}
		if (r.Protocol == "all" || r.Protocol == "icmp") && canonical != "*" {
			return fail("this protocol requires all ports")
		}
		if platform == "windows" && r.Protocol != "all" {
			return fail("Windows supports address-level matching only")
		}
		r.Ports = canonical
		for _, p := range ports {
			if dst.Overlaps(cgnat) {
				// Android's existing campus-network exception is deliberately narrow.
				if (platform != "android" && platform != "linux") || r.Interface == "system" || !local.IsValid() || p.first == 0 || r.Protocol == "icmp" || r.Protocol == "all" || dst.Bits() < cgnat.Bits() || !cgnat.Contains(dst.Addr()) {
					return fail("Tailnet range requires an explicit Android/Linux interface, local network and TCP/UDP ports")
				}
				if dst.Contains(quad100) && p.first <= 53 && p.last >= 53 {
					return fail("MagicDNS port 53 is reserved")
				}
			}
			for _, proto := range protos {
				if len(allEntries) == MaxSelectors {
					return fail("too many selectors")
				}
				e := entry{selector: selector{dst, proto, p.first, p.last}, Device: r.Interface, Local: local, When: r.When, Row: i, Slot: i}
				allEntries = append(allEntries, e)
				if !r.Enabled {
					continue
				}
				for _, prev := range entries {
					if overlap(prev.selector, e.selector) && (priorityCmp(prev.selector, e.selector) == 0 || platform == "windows" && prev.Device != e.Device) {
						return fail(fmt.Sprintf("ambiguous overlap with rule %d", prev.Row+1))
					}
				}
				entries = append(entries, e)
			}
		}
		result = append(result, r)
	}
	// Reserve positions for disabled selectors: toggling one independent
	// rule must not reassign every other rule's lookup priority.
	sort.SliceStable(allEntries, func(i, j int) bool { return priorityCmp(allEntries[i].selector, allEntries[j].selector) < 0 })
	entries = entries[:0]
	var usedRanks [MaxSelectors]bool
	var rowRanks [MaxRules]int
	for i, e := range allEntries {
		if !result[e.Row].Enabled {
			continue
		}
		e.Rank = uint32(i)
		if r := result[e.Row]; r.planSlot != 0 {
			rank := r.planRanks[rowRanks[e.Row]]
			rowRanks[e.Row]++
			if rank == 0 || rank > MaxSelectors || r.planSlot > MaxRules {
				return nil, nil, fmt.Errorf("invalid internal plan")
			}
			e.Rank = uint32(rank - 1)
			e.Slot = int(r.planSlot - 1)
		}
		if usedRanks[e.Rank] {
			return nil, nil, fmt.Errorf("duplicate internal selector rank")
		}
		usedRanks[e.Rank] = true
		entries = append(entries, e)
	}
	if len(ConfigJSON(result)) > MaxConfigBytes {
		return nil, nil, fmt.Errorf("configuration exceeds %d bytes", MaxConfigBytes)
	}
	return result, entries, nil
}
func ParseRules(text, platform string) ([]RuleSpec, error) {
	rules, _, err := parseRules(text, platform)
	return rules, err
}

// Decode and normalize once; callers building an applied plan also need the
// selectors from the same validation pass.
func parseRules(text, platform string) ([]RuleSpec, []entry, error) {
	if len(text) > MaxConfigBytes {
		return nil, nil, fmt.Errorf("configuration exceeds %d bytes", MaxConfigBytes)
	}
	if strings.TrimSpace(text) == "" {
		return []RuleSpec{}, nil, nil
	}
	var rules []RuleSpec
	d := json.NewDecoder(strings.NewReader(text))
	d.DisallowUnknownFields()
	if err := d.Decode(&rules); err != nil {
		return nil, nil, fmt.Errorf("invalid rule JSON: %w", err)
	}
	if err := d.Decode(new(any)); err != io.EOF {
		return nil, nil, fmt.Errorf("trailing JSON data")
	}
	return Normalize(rules, platform)
}
func ConfigJSON(rules []RuleSpec) string {
	if rules == nil {
		rules = []RuleSpec{}
	}
	b, _ := json.Marshal(rules)
	return string(b)
}
func editConfig(old, next, expected string) ([]RuleSpec, []entry, error) {
	if expected != old {
		return nil, nil, fmt.Errorf("config-changed")
	}
	return parseRules(next, "android")
}

// ParseUpdate is the desktop CLI/API transaction format. A raw array is an
// unconditional explicit CLI replacement. The editor always includes expected.
func ParseUpdate(text, platform string) ([]RuleSpec, *string, *string, *string, error) {
	if strings.HasPrefix(strings.TrimSpace(text), "{") {
		var tx struct {
			Expected        json.RawMessage `json:"expected"`
			ExpectedSession string          `json:"expectedSession"`
			ExpectedAccount string          `json:"expectedAccount"`
			Rules           json.RawMessage `json:"rules"`
		}
		d := json.NewDecoder(strings.NewReader(text))
		d.DisallowUnknownFields()
		if e := d.Decode(&tx); e != nil {
			return nil, nil, nil, nil, e
		}
		if e := d.Decode(new(any)); e != io.EOF {
			return nil, nil, nil, nil, fmt.Errorf("trailing transaction data")
		}
		if len(tx.Expected) == 0 || len(tx.Rules) == 0 || !validExpectedAccount(tx.ExpectedAccount) || !validPolicySession(tx.ExpectedSession) {
			return nil, nil, nil, nil, fmt.Errorf("expected session, account, expected rules and rules required")
		}
		old, e := ParseRules(string(tx.Expected), platform)
		if e != nil {
			return nil, nil, nil, nil, e
		}
		next, e := ParseRules(string(tx.Rules), platform)
		if e != nil {
			return nil, nil, nil, nil, e
		}
		expected := ConfigJSON(old)
		return next, &expected, &tx.ExpectedAccount, &tx.ExpectedSession, nil
	}
	rules, e := ParseRules(text, platform)
	return rules, nil, nil, nil, e
}

func validPolicySession(s string) bool { return validHexID(s, 32) }

func validHexID(s string, length int) bool {
	if len(s) != length {
		return false
	}
	for _, r := range s {
		if !(r >= '0' && r <= '9' || r >= 'a' && r <= 'f') {
			return false
		}
	}
	return true
}

func validExpectedAccount(text string) bool {
	owner, node, ok := strings.Cut(text, ":")
	id, e := strconv.ParseUint(owner, 10, 64)
	if !ok || e != nil || id == 0 || strconv.FormatUint(id, 10) != owner || len(node) < 1 || len(node) > 96 {
		return false
	}
	for _, r := range node {
		if !(r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' || r == '_' || r == '-') {
			return false
		}
	}
	return true
}

// CGNATException contains only previously validated, narrow return-path
// matches. It never weakens other firewall rules or permits new connections.
type CGNATException struct {
	Destination netip.Prefix
	Interface   string
	Protocol    uint8
	First, Last uint16
}

func CGNATExceptions(rules []RuleSpec, platform string) ([]CGNATException, error) {
	_, entries, e := Normalize(rules, platform)
	if e != nil {
		return nil, e
	}
	var out []CGNATException
	for _, r := range entries {
		if r.Dst.Overlaps(cgnat) {
			out = append(out, CGNATException{r.Dst, r.Device, r.Proto, r.Port, r.EndPort})
		}
	}
	return out, nil
}

func HasEnabled(rules []RuleSpec) bool {
	for _, rule := range rules {
		if rule.Enabled {
			return true
		}
	}
	return false
}

// RouteEventRelevant ignores unrelated route churn for disabled or different
// destination rules. An invalid prefix signals a rule/interface-wide event.
func RouteEventRelevant(rules []RuleSpec, changed []netip.Prefix) bool {
	for _, r := range rules {
		if !r.Enabled {
			continue
		}
		dst, err := netip.ParsePrefix(r.Destination)
		if err != nil {
			continue
		}
		for _, p := range changed {
			if !p.IsValid() || p.Overlaps(dst) {
				return true
			}
		}
	}
	return false
}
