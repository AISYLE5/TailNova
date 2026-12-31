// SPDX-License-Identifier: BSD-3-Clause
// Package route resolves Android netd's system default from its RPDB, not
// from a destination lookup that can already include TailNova policy.
package route

import (
	"encoding/binary"
	"os"
	"strconv"
	"strings"
	"syscall"
)

const (
	PolicyPriorityBase = 18100
	CorePriorityBase   = 18200
	LegacyDefault      = 22000
	ModernDefault      = 31000
	AmbiguousDefault   = ^uint32(0)
)

var native = binary.NativeEndian

func Tables(path string) (map[string]uint32, error) {
	raw, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	ids := map[string]uint32{}
	for _, line := range strings.Split(string(raw), "\n") {
		f := strings.Fields(line)
		if len(f) != 2 {
			continue
		}
		id, err := strconv.ParseUint(f[0], 10, 32)
		if err == nil && id >= 1000 && id < 1000000000 {
			ids[f[1]] = uint32(id)
		}
	}
	return ids, nil
}

func DumpRules() ([]syscall.NetlinkMessage, error) {
	var messages []syscall.NetlinkMessage
	for _, family := range []int{syscall.AF_INET, syscall.AF_INET6} {
		raw, err := syscall.NetlinkRIB(syscall.RTM_GETRULE, family)
		if family == syscall.AF_INET6 && err == syscall.EAFNOSUPPORT {
			continue
		}
		if err != nil {
			return nil, err
		}
		msgs, err := syscall.ParseNetlinkMessage(raw)
		if err != nil {
			return nil, err
		}
		messages = append(messages, msgs...)
	}
	return messages, nil
}

func attrs(m syscall.NetlinkMessage) (map[uint16][]byte, error) {
	m.Header.Type = syscall.RTM_NEWROUTE // same 12-byte header
	list, err := syscall.ParseNetlinkRouteAttr(&m)
	if err != nil {
		return nil, err
	}
	a := make(map[uint16][]byte, len(list))
	for _, v := range list {
		a[v.Attr.Type] = v.Value
	}
	return a, nil
}

func number(b []byte) uint32 {
	if len(b) != 4 {
		return 0
	}
	return native.Uint32(b)
}

func table(h, b []byte) uint32 {
	if len(b) == 4 {
		return number(b)
	}
	return uint32(h[4])
}

// AOSP Android 11 uses 22000; Android 14/16 use 31000 and reserve
// 22000 for per-UID implicit rules. Do not mistake that rule for the
// system default if the actual modern default is absent during a switch.
func DefaultTables(msgs []syscall.NetlinkMessage, ids map[string]uint32) (map[bool]uint32, error) {
	type candidate struct {
		family          bool
		priority, table uint32
		valid           bool
	}
	var candidates []candidate
	modern := false
	allowed := map[uint32]bool{}
	for name, id := range ids {
		if name != "lo" && !strings.HasPrefix(name, "tailscale") && !strings.HasPrefix(name, "tailnova") &&
			!strings.HasPrefix(name, "tun") && !strings.HasPrefix(name, "wg") {
			allowed[id] = true
		}
	}
	for _, m := range msgs {
		h := m.Data
		if m.Header.Type != syscall.RTM_NEWRULE || len(h) < 12 || h[0] != syscall.AF_INET && h[0] != syscall.AF_INET6 {
			continue
		}
		a, err := attrs(m)
		if err != nil {
			return nil, err
		}
		pref := number(a[6]) // FRA_PRIORITY
		// The modern priority ladder includes implicit/local/VPN/UID
		// rules between the legacy default and the new system default.
		if pref >= 23000 && pref <= ModernDefault && pref%1000 == 0 {
			modern = true
		}
		if pref != LegacyDefault && pref != ModernDefault {
			continue
		}
		valid := h[1] == 0 && h[2] == 0 && h[3] == 0 && h[7] == 1 && number(h[8:12]) == 0
		t := table(h, a[15])
		valid = valid && allowed[t]
		for k, v := range a {
			switch k {
			case 6, 15, 18, 21: // priority, table, pad, protocol
			case 3: // IIF
				valid = valid && string(v) == "lo\x00"
			case 10: // FWMARK must match unmarked traffic
				valid = valid && len(v) == 4 && (number(v) == 0 || len(a[16]) == 4 && number(v)&number(a[16]) == 0)
			case 16: // FWMASK
				valid = valid && len(v) == 4
			case 13, 14: // disabled suppress selectors
				valid = valid && number(v) == ^uint32(0)
			default:
				valid = false
			}
		}
		candidates = append(candidates, candidate{h[0] == syscall.AF_INET, pref, t, valid})
	}
	result := map[bool]uint32{}
	priority := uint32(LegacyDefault)
	if modern {
		priority = ModernDefault
	}
	for _, c := range candidates {
		if c.priority != priority {
			continue
		}
		if !c.valid || result[c.family] != 0 && result[c.family] != c.table {
			result[c.family] = AmbiguousDefault
		} else {
			result[c.family] = c.table
		}
	}
	return result, nil
}

func Defaults(path string, msgs []syscall.NetlinkMessage) (map[bool]uint32, error) {
	ids, err := Tables(path)
	if err != nil {
		return nil, err
	}
	return DefaultTables(msgs, ids)
}
