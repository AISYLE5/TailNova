// SPDX-License-Identifier: BSD-3-Clause
package route

import (
	"errors"
	"fmt"
	"net/netip"
	"syscall"
)

const (
	coreOwner   = 243
	lookup      = 1
	unreachable = 7
	invert      = 2
)

type coreRule struct {
	family, action                     uint8
	priority, table, mark, mask        uint32
	dst                                netip.Prefix
	inverted, suppressDefault, invalid bool
}

type ruleSlot struct {
	family   uint8
	priority uint32
}

func (r coreRule) slot() ruleSlot { return ruleSlot{r.family, r.priority} }

// AOSP 11 has prohibit-non-VPN at 12500, 14/16 at 14000. All
// our priorities are after those rules and explicit interface selection,
// before either generation's ordinary implicit/default network lookup.
func corePlan(defaults map[bool]uint32, ipv6 bool, tunnel, subnetMark, bypassMark, mask uint32) []coreRule {
	var out []coreRule
	for _, v4 := range []bool{true, false} {
		if !v4 && !ipv6 {
			continue
		}
		family := uint8(syscall.AF_INET)
		dst := netip.MustParsePrefix("100.64.0.0/10")
		if !v4 {
			family = syscall.AF_INET6
			dst = netip.MustParsePrefix("fd7a:115c:a1e0::/48")
		}
		// Install the marked-traffic terminal first so an unavailable
		// default cannot fall through to the Tailscale exit route.
		out = append(out,
			coreRule{family: family, action: unreachable, priority: CorePriorityBase + 3, mark: subnetMark & mask, mask: mask},
			coreRule{family: family, action: lookup, priority: CorePriorityBase, table: tunnel, dst: dst},
			coreRule{family: family, action: lookup, priority: CorePriorityBase + 1, table: syscall.RT_TABLE_MAIN, mark: subnetMark & mask, mask: mask, suppressDefault: true},
		)
		if t := defaults[v4]; t != 0 && t != AmbiguousDefault && t != tunnel {
			out = append(out, coreRule{family: family, action: lookup, priority: CorePriorityBase + 2, table: t, mark: subnetMark & mask, mask: mask})
		}
		out = append(out, coreRule{family: family, action: lookup, priority: CorePriorityBase + 4, table: tunnel, mark: bypassMark & mask, mask: mask, inverted: true})
	}
	return out
}

func attr(b []byte, key uint16, value []byte) []byte {
	b = native.AppendUint16(b, uint16(4+len(value)))
	b = native.AppendUint16(b, key)
	b = append(b, value...)
	for len(b)%4 != 0 {
		b = append(b, 0)
	}
	return b
}

func (r coreRule) data() []byte {
	h := make([]byte, 12)
	h[0], h[7] = r.family, r.action
	if r.dst.IsValid() {
		h[1] = byte(r.dst.Bits())
		h = attr(h, 1, r.dst.Addr().AsSlice())
	}
	if r.inverted {
		native.PutUint32(h[8:12], invert)
	}
	h = attr(h, 6, native.AppendUint32(nil, r.priority))
	h = attr(h, 21, []byte{coreOwner})
	if r.table != 0 {
		h = attr(h, 15, native.AppendUint32(nil, r.table))
	}
	if r.mask != 0 {
		h = attr(h, 10, native.AppendUint32(nil, r.mark))
		h = attr(h, 16, native.AppendUint32(nil, r.mask))
	}
	if r.suppressDefault {
		h = attr(h, 14, native.AppendUint32(nil, 0))
	}
	return h
}

func changeRule(data []byte, add bool) error {
	op, flags := uint16(syscall.RTM_DELRULE), uint16(syscall.NLM_F_REQUEST|syscall.NLM_F_ACK)
	if add {
		op = syscall.RTM_NEWRULE
		flags |= syscall.NLM_F_CREATE | syscall.NLM_F_EXCL
	}
	b := make([]byte, syscall.NLMSG_HDRLEN)
	native.PutUint32(b, uint32(len(b)+len(data)))
	native.PutUint16(b[4:], op)
	native.PutUint16(b[6:], flags)
	native.PutUint32(b[8:], 1)
	b = append(b, data...)
	fd, err := syscall.Socket(syscall.AF_NETLINK, syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, syscall.NETLINK_ROUTE)
	if err != nil {
		return err
	}
	defer syscall.Close(fd)
	if err = syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &syscall.Timeval{Sec: 3}); err != nil {
		return err
	}
	if err = syscall.Sendto(fd, b, 0, &syscall.SockaddrNetlink{Family: syscall.AF_NETLINK}); err != nil {
		return err
	}
	var buf [4096]byte
	n, from, err := syscall.Recvfrom(fd, buf[:], 0)
	if err != nil {
		return err
	}
	if n < 20 || from.(*syscall.SockaddrNetlink).Pid != 0 || native.Uint16(buf[4:]) != syscall.NLMSG_ERROR || native.Uint32(buf[8:]) != 1 {
		return fmt.Errorf("invalid route rule ACK")
	}
	if code := int32(native.Uint32(buf[16:])); code != 0 {
		return syscall.Errno(-code)
	}
	return nil
}

func snapshot(msgs []syscall.NetlinkMessage) (map[coreRule][]byte, map[ruleSlot]bool, error) {
	have := map[coreRule][]byte{}
	foreign := map[ruleSlot]bool{}
	for _, m := range msgs {
		h := m.Data
		if m.Header.Type != syscall.RTM_NEWRULE || len(h) < 12 || h[0] != syscall.AF_INET && h[0] != syscall.AF_INET6 {
			continue
		}
		a, err := attrs(m)
		if err != nil {
			return nil, nil, err
		}
		pref := number(a[6])
		if pref < CorePriorityBase || pref > CorePriorityBase+4 {
			continue
		}
		slot := ruleSlot{h[0], pref}
		if string(a[21]) != string([]byte{coreOwner}) {
			foreign[slot] = true
			continue
		}
		r := coreRule{family: h[0], action: h[7], priority: pref, table: table(h, a[15]), mark: number(a[10]), mask: number(a[16]), inverted: number(h[8:12])&invert != 0}
		if p, ok := netip.AddrFromSlice(a[1]); ok {
			r.dst = netip.PrefixFrom(p, int(h[1]))
		}
		r.suppressDefault = len(a[14]) == 4 && number(a[14]) == 0
		r.invalid = h[2] != 0 || h[3] != 0 || number(h[8:12])&^invert != 0 || h[1] != 0 && !r.dst.IsValid()
		for key, value := range a {
			switch key {
			case 1, 6, 10, 15, 16, 18, 21:
			case 13:
				r.invalid = r.invalid || number(value) != ^uint32(0)
			case 14:
				r.invalid = r.invalid || number(value) != 0 && number(value) != ^uint32(0)
			default:
				r.invalid = true
			}
		}
		have[r] = h
	}
	return have, foreign, nil
}

// Reconcile all and only our tagged base rules. A network switch replaces
// the old actual mark/table entry; cleanup never rediscovers a new default.
func ReconcileCore(enable, ipv6 bool, tunnel, subnetMark, bypassMark, mask uint32) error {
	msgs, err := DumpRules()
	if err != nil {
		return err
	}
	have, foreign, err := snapshot(msgs)
	if err != nil {
		return err
	}
	var wanted []coreRule
	if enable {
		// No default is normal while offline. Connected subnet replies
		// and Tailnet routing remain usable; other forwarding fails closed.
		defaults, _ := Defaults("/data/misc/net/rt_tables", msgs)
		wanted = corePlan(defaults, ipv6, tunnel, subnetMark, bypassMark, mask)
	}
	want := map[coreRule]bool{}
	for _, r := range wanted {
		if foreign[r.slot()] {
			err := fmt.Errorf("Android core policy priority %d already in use", r.priority)
			// Retire only the old forwarding exit. Keep static tunnel and
			// terminal rules so a transient conflict cannot disable protection.
			for old, data := range have {
				if old.priority == CorePriorityBase+2 {
					if e := changeRule(data, false); e != nil && !errors.Is(e, syscall.ENOENT) {
						err = errors.Join(err, e)
					}
				}
			}
			return err
		}
		want[r] = true
	}
	for r, data := range have {
		if !want[r] {
			if err := changeRule(data, false); err != nil && !errors.Is(err, syscall.ENOENT) {
				return err
			}
		}
	}
	var added []coreRule
	for _, r := range wanted {
		if _, ok := have[r]; ok {
			continue
		}
		if err := changeRule(r.data(), true); err != nil {
			return rollbackRules(added, err)
		}
		added = append(added, r)
	}
	if len(added) == 0 {
		return nil
	}
	msgs, err = DumpRules()
	if err != nil {
		return rollbackRules(added, err)
	}
	actual, foreign, err := snapshot(msgs)
	if err != nil {
		return rollbackRules(added, err)
	}
	for r := range want {
		if _, ok := actual[r]; !ok || foreign[r.slot()] {
			return rollbackRules(added, fmt.Errorf("kernel did not confirm tagged Android routing rule %d", r.priority))
		}
	}
	return nil
}

func rollbackRules(added []coreRule, err error) error {
	for _, r := range added {
		if e := changeRule(r.data(), false); e != nil && !errors.Is(e, syscall.ENOENT) {
			err = errors.Join(err, e)
		}
	}
	return err
}
