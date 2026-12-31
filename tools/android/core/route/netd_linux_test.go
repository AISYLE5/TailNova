// SPDX-License-Identifier: BSD-3-Clause
package route

import (
	"net/netip"
	"syscall"
	"testing"
)

func netdRule(family uint8, pref, table uint32, uid bool) syscall.NetlinkMessage {
	h := make([]byte, 12)
	h[0], h[7] = family, lookup
	h = attr(h, 6, native.AppendUint32(nil, pref))
	h = attr(h, 15, native.AppendUint32(nil, table))
	h = attr(h, 3, []byte("lo\x00"))
	h = attr(h, 10, native.AppendUint32(nil, 0))
	h = attr(h, 16, native.AppendUint32(nil, 0xffff))
	if uid {
		h = attr(h, 20, make([]byte, 8))
	}
	return syscall.NetlinkMessage{Header: syscall.NlMsghdr{Type: syscall.RTM_NEWRULE}, Data: h}
}

func TestNetdActualPriorityLayouts(t *testing.T) {
	ids := map[string]uint32{"wlan0": 2024, "rmnet0": 2025}
	for _, pref := range []uint32{22000, 31000} {
		messages := []syscall.NetlinkMessage{netdRule(syscall.AF_INET, pref, 2024, false), netdRule(syscall.AF_INET6, pref, 2025, false)}
		if pref == 31000 {
			// Android 14/16 uses the former default slot for per-UID
			// implicit network selection. It must never be selected.
			messages = append(messages, netdRule(syscall.AF_INET, 22000, 2025, true))
		}
		tables, err := DefaultTables(messages, ids)
		if err != nil || tables[true] != 2024 || tables[false] != 2025 {
			t.Fatal(pref, tables, err)
		}
	}
	// During a modern partial disconnection do not borrow the old slot.
	tables, err := DefaultTables([]syscall.NetlinkMessage{netdRule(syscall.AF_INET, 31000, 2024, false), netdRule(syscall.AF_INET6, 22000, 2025, true)}, ids)
	if err != nil || tables[true] != 2024 || tables[false] != 0 {
		t.Fatal(tables, err)
	}
}

func TestCorePlanNetworkSwitchAndOwnership(t *testing.T) {
	const subnet, bypass, mask = 0x8000000, 0x10020000, 0x1e000000
	first := corePlan(map[bool]uint32{true: 2024, false: 2025}, true, 52, subnet, bypass, mask)
	next := corePlan(map[bool]uint32{true: 2026}, true, 52, subnet, bypass, mask)
	if len(first) != 10 || len(next) != 9 {
		t.Fatal(first, next)
	}
	var msgs []syscall.NetlinkMessage
	for _, r := range first {
		msgs = append(msgs, syscall.NetlinkMessage{Header: syscall.NlMsghdr{Type: syscall.RTM_NEWRULE}, Data: r.data()})
	}
	// An external exact-priority rule must not be taken as owned.
	f := netdRule(syscall.AF_INET, CorePriorityBase+2, 2027, false)
	msgs = append(msgs, f)
	have, foreign, err := snapshot(msgs)
	if err != nil || len(have) != len(first) || !foreign[ruleSlot{syscall.AF_INET, CorePriorityBase + 2}] {
		t.Fatal(have, foreign, err)
	}
	for _, r := range first {
		if _, ok := have[r]; !ok {
			t.Fatal("exact rule decode failed", r)
		}
	}
	bySlot := map[ruleSlot]coreRule{}
	for _, r := range next {
		bySlot[r.slot()] = r
		if r.priority == CorePriorityBase+4 && r.mark != bypass&mask {
			t.Fatal("bypass mark outside its mask", r)
		}
		if r.dst.IsValid() && r.dst != netip.MustParsePrefix("100.64.0.0/10") && r.dst != netip.MustParsePrefix("fd7a:115c:a1e0::/48") {
			t.Fatal(r)
		}
	}
	v4 := bySlot[ruleSlot{syscall.AF_INET, 18202}]
	_, v6Default := bySlot[ruleSlot{syscall.AF_INET6, 18202}]
	terminal := bySlot[ruleSlot{syscall.AF_INET6, 18203}]
	main := bySlot[ruleSlot{syscall.AF_INET, 18201}]
	if v4.table != 2026 || v6Default || terminal.action != unreachable || terminal.mark != subnet || !main.suppressDefault {
		t.Fatal(next)
	}
}
