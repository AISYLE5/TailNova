// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"encoding/binary"
	"errors"
	"fmt"
	"net/netip"
	"syscall"
)

// Android's ip does not understand ipproto and dport. Talk to the
// kernel directly and verify the selectors on dump: old kernels may
// silently ignore unknown attributes.
const (
	owner         = 242 // private FRA_PROTOCOL tag
	fraDst        = 1
	fraIIF        = 3
	fraPriority   = 6
	fraTable      = 15
	fraProtocol   = 21
	fraIPProto    = 22
	fraDportRange = 24
)

var native = binary.NativeEndian

type rule struct {
	selector
	Table    uint32
	Priority uint32
}

func attr(buf []byte, kind uint16, data []byte) []byte {
	buf = native.AppendUint16(buf, uint16(4+len(data)))
	buf = native.AppendUint16(buf, kind)
	buf = append(buf, data...)
	for len(buf)%4 != 0 {
		buf = append(buf, 0)
	}
	return buf
}

func (r rule) message(add bool) []byte {
	op, flags := uint16(syscall.RTM_DELRULE), uint16(syscall.NLM_F_REQUEST|syscall.NLM_F_ACK)
	if add {
		op = syscall.RTM_NEWRULE
		flags |= syscall.NLM_F_CREATE | syscall.NLM_F_EXCL
	}
	b := make([]byte, syscall.NLMSG_HDRLEN+12)
	native.PutUint16(b[4:], op)
	native.PutUint16(b[6:], flags)
	native.PutUint32(b[8:], 1)
	h := b[syscall.NLMSG_HDRLEN:]
	family := byte(syscall.AF_INET)
	if r.Dst.Addr().Is6() {
		family = syscall.AF_INET6
	}
	h[0], h[1], h[7] = family, byte(r.Dst.Bits()), 1 // FR_ACT_TO_TBL
	b = attr(b, fraPriority, native.AppendUint32(nil, r.Priority))
	b = attr(b, fraTable, native.AppendUint32(nil, r.Table))
	b = attr(b, fraIIF, []byte("lo\x00")) // locally originated packets only
	b = attr(b, fraDst, r.Dst.Addr().AsSlice())
	b = attr(b, fraProtocol, []byte{owner})
	if r.Proto != 0 {
		b = attr(b, fraIPProto, []byte{r.Proto})
	}
	if r.Port != 0 {
		ports := native.AppendUint16(nil, r.Port)
		b = attr(b, fraDportRange, native.AppendUint16(ports, r.EndPort))
	}
	native.PutUint32(b, uint32(len(b)))
	return b
}

func (r rule) change(add bool) error {
	fd, err := syscall.Socket(syscall.AF_NETLINK, syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, syscall.NETLINK_ROUTE)
	if err != nil {
		return err
	}
	defer syscall.Close(fd)
	if err = syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &syscall.Timeval{Sec: 3}); err != nil {
		return err
	}
	if err = syscall.Sendto(fd, r.message(add), 0, &syscall.SockaddrNetlink{Family: syscall.AF_NETLINK}); err != nil {
		return err
	}
	var buf [4096]byte
	n, from, err := syscall.Recvfrom(fd, buf[:], 0)
	if err != nil {
		return err
	}
	if n < 20 || from.(*syscall.SockaddrNetlink).Pid != 0 || native.Uint16(buf[4:]) != syscall.NLMSG_ERROR || native.Uint32(buf[8:]) != 1 {
		return errors.New("invalid netlink ACK")
	}
	if code := int32(native.Uint32(buf[16:])); code != 0 {
		return syscall.Errno(-code)
	}
	return nil
}

// Both fib_rule_hdr and rtmsg are 12 bytes with attributes following.
func dump(op int) ([]syscall.NetlinkMessage, error) {
	var out []syscall.NetlinkMessage
	for _, family := range []int{syscall.AF_INET, syscall.AF_INET6} {
		b, err := syscall.NetlinkRIB(op, family)
		if err != nil {
			if family == syscall.AF_INET6 && errors.Is(err, syscall.EAFNOSUPPORT) {
				continue
			}
			return nil, err
		}
		msgs, err := syscall.ParseNetlinkMessage(b)
		if err != nil {
			return nil, err
		}
		out = append(out, msgs...)
	}
	return out, nil
}

func attrs(m syscall.NetlinkMessage) (map[uint16][]byte, error) {
	m.Header.Type = syscall.RTM_NEWROUTE // same attribute offset as RTM_NEWRULE
	list, err := syscall.ParseNetlinkRouteAttr(&m)
	if err != nil {
		return nil, err
	}
	a := make(map[uint16][]byte)
	for _, v := range list {
		a[v.Attr.Type] = v.Value
	}
	return a, nil
}

func num(b []byte) uint32 {
	if len(b) != 4 {
		return 0
	}
	return native.Uint32(b)
}

func table(h []byte, b []byte) uint32 {
	if len(b) == 4 {
		return num(b)
	}
	return uint32(h[4])
}

type ruleSlot struct {
	priority uint32
	v4       bool
}

func (r rule) slot() ruleSlot { return ruleSlot{r.Priority, r.Dst.Addr().Is4()} }

func owned() (map[rule]bool, error) { have, _, err := ownedAndForeign(); return have, err }
func ownedAndForeign() (map[rule]bool, map[ruleSlot]bool, error) {
	msgs, err := dump(syscall.RTM_GETRULE)
	if err != nil {
		return nil, nil, err
	}
	return decodeOwnedRules(msgs)
}
func decodeOwnedRules(msgs []syscall.NetlinkMessage) (map[rule]bool, map[ruleSlot]bool, error) {
	found := make(map[rule]bool)
	foreign := make(map[ruleSlot]bool)
	for _, m := range msgs {
		if m.Header.Type != syscall.RTM_NEWRULE || len(m.Data) < 12 {
			continue
		}
		a, err := attrs(m)
		if err != nil {
			return nil, nil, err
		}
		pref := num(a[fraPriority])
		if pref < policyPriorityBase || pref >= policyPriorityBase+MaxSelectors {
			continue
		}
		h := m.Data
		if h[0] != syscall.AF_INET && h[0] != syscall.AF_INET6 {
			continue
		}
		slot := ruleSlot{pref, h[0] == syscall.AF_INET}
		if string(a[fraProtocol]) != string([]byte{owner}) || string(a[fraIIF]) != "lo\x00" {
			foreign[slot] = true
			continue
		}
		// Only the exact locally-originated selector fields belong to us.
		valid := h[2] == 0 && h[3] == 0 && h[7] == 1 && num(h[8:12]) == 0
		for key, value := range a {
			switch key {
			case fraDst, fraIIF, fraPriority, fraTable, fraProtocol, fraIPProto, fraDportRange, 18:
			case 14, 13: // a kernel may report disabled suppress selectors
				if num(value) != ^uint32(0) {
					valid = false
				}
			default:
				valid = false
			}
		}
		if !valid {
			foreign[slot] = true
			continue
		}
		dst, ok := netip.AddrFromSlice(a[fraDst])
		p := a[fraDportRange]
		protocol := a[fraIPProto]
		if !ok || len(protocol) > 1 || (len(p) != 0 && len(p) != 4) {
			return nil, nil, fmt.Errorf("invalid managed rule at %d", pref)
		}
		r := rule{selector: selector{Dst: netip.PrefixFrom(dst, int(m.Data[1]))}, Table: table(m.Data, a[fraTable]), Priority: pref}
		if len(protocol) == 1 {
			r.Proto = protocol[0]
		}
		if len(p) == 4 {
			r.Port = native.Uint16(p)
			r.EndPort = native.Uint16(p[2:])
			if r.Port == 0 || r.EndPort < r.Port {
				return nil, nil, fmt.Errorf("invalid managed port range")
			}
		}

		found[r] = true
	}
	return found, foreign, nil
}
