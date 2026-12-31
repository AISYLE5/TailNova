// SPDX-License-Identifier: BSD-3-Clause
package linuxfw

import (
	"encoding/binary"
	"fmt"
	"net"
	"strconv"
	"strings"

	"github.com/google/nftables"
	"github.com/google/nftables/expr"
	"tailscale.com/tnpolicy"
)

const tailnovaBypassTag = "tn-cgnat-bypass-v2"

// Sync only tagged, established reply exceptions inside TailNova's own input
// chain. RETURN preserves every firewall rule outside this chain.
func SetTailNovaCGNATExceptions(runner NetfilterRunner, want []bridge.CGNATException) error {
	if runner == nil {
		if len(want) == 0 {
			return nil
		}
		return fmt.Errorf("CGNAT bypass requires private netfilter chain")
	}
	switch r := runner.(type) {
	case *iptablesRunner:
		needed := map[string][]string{}
		for _, e := range want {
			proto := "tcp"
			if e.Protocol == 17 {
				proto = "udp"
			}
			port := strconv.Itoa(int(e.First))
			if e.Last != e.First {
				port += ":" + strconv.Itoa(int(e.Last))
			}
			args := []string{"-s", e.Destination.String(), "-i", e.Interface, "-p", proto, "-m", proto, "--sport", port, "-m", "conntrack", "--ctstate", "ESTABLISHED", "--ctdir", "REPLY", "-m", "comment", "--comment", tailnovaBypassTag, "-j", "RETURN"}
			needed[strings.Join(args, " ")] = args
		}
		existing, err := r.ipt4.List("filter", "tn-input")
		if err != nil {
			if len(want) == 0 && isNotExistError(err) {
				return nil
			}
			return err
		}
		beforeOthers := true
		for _, line := range existing {
			spec, ok := strings.CutPrefix(line, "-A tn-input ")
			if !ok {
				continue
			}
			spec = strings.ReplaceAll(spec, "\""+tailnovaBypassTag+"\"", tailnovaBypassTag)
			if !strings.HasSuffix(spec, " --comment "+tailnovaBypassTag+" -j RETURN") {
				beforeOthers = false
				continue
			}
			if _, ok := needed[spec]; ok && beforeOthers {
				delete(needed, spec)
				continue
			}
			if err := r.ipt4.Delete("filter", "tn-input", strings.Fields(spec)...); err != nil {
				return err
			}
		}
		for _, args := range needed {
			if err := r.ipt4.Insert("filter", "tn-input", 1, args...); err != nil {
				return err
			}
		}
		return nil
	case *nftablesRunner:
		if r.nft4.Filter == nil {
			if len(want) == 0 {
				return nil
			}
			return fmt.Errorf("private nftables filter missing")
		}
		chain, err := getChainFromTable(r.conn, r.nft4.Filter, chainNameInput)
		if err != nil {
			if len(want) == 0 {
				return nil
			}
			return err
		}
		existing, err := r.conn.GetRules(r.nft4.Filter, chain)
		if err != nil {
			return err
		}
		needed := map[string]*nftables.Rule{}
		for _, e := range want {
			rule := tailnovaReplyRule(r.nft4.Filter, chain, e)
			key, err := tailnovaExprKey(rule)
			if err != nil {
				return err
			}
			needed[key] = rule
		}
		changed, beforeOthers := false, true
		for _, rule := range existing {
			if string(rule.UserData) != tailnovaBypassTag {
				beforeOthers = false
				continue
			}
			// Keep only exact verified expressions ahead of other filters.
			// A tagged entry moved below the drop is reinserted at the head.
			key, err := tailnovaExprKey(rule)
			if err == nil && beforeOthers {
				if _, ok := needed[key]; ok {
					delete(needed, key)
					continue
				}
			}
			if err := r.conn.DelRule(rule); err != nil {
				return err
			}
			changed = true
		}
		for _, rule := range needed {
			r.conn.InsertRule(rule)
			changed = true
		}
		if !changed {
			return nil
		}
		return r.conn.Flush()
	default:
		if len(want) == 0 {
			return nil
		}
		return fmt.Errorf("unsupported private firewall backend")
	}
}
func tailnovaReplyRule(table *nftables.Table, chain *nftables.Chain, e bridge.CGNATException) *nftables.Rule {
	first := binary.BigEndian.AppendUint16(nil, e.First)
	last := binary.BigEndian.AppendUint16(nil, e.Last)
	var ports expr.Any = &expr.Cmp{Op: expr.CmpOpEq, Register: 1, Data: first}
	if e.First != e.Last {
		ports = &expr.Range{Op: expr.CmpOpEq, Register: 1, FromData: first, ToData: last}
	}
	return &nftables.Rule{Table: table, Chain: chain, UserData: []byte(tailnovaBypassTag), Exprs: []expr.Any{
		&expr.Meta{Key: expr.MetaKeyIIFNAME, Register: 1}, &expr.Cmp{Op: expr.CmpOpEq, Register: 1, Data: append([]byte(e.Interface), 0)},
		&expr.Payload{DestRegister: 1, Base: expr.PayloadBaseNetworkHeader, Offset: 12, Len: 4},
		&expr.Bitwise{SourceRegister: 1, DestRegister: 1, Len: 4, Mask: net.CIDRMask(e.Destination.Bits(), 32), Xor: []byte{0, 0, 0, 0}},
		&expr.Cmp{Op: expr.CmpOpEq, Register: 1, Data: e.Destination.Addr().AsSlice()},
		&expr.Meta{Key: expr.MetaKeyL4PROTO, Register: 1}, &expr.Cmp{Op: expr.CmpOpEq, Register: 1, Data: []byte{e.Protocol}},
		&expr.Payload{DestRegister: 1, Base: expr.PayloadBaseTransportHeader, Offset: 0, Len: 2}, ports,
		&expr.Ct{Register: 1, Key: expr.CtKeySTATE},
		&expr.Bitwise{SourceRegister: 1, DestRegister: 1, Len: 4, Mask: binary.NativeEndian.AppendUint32(nil, expr.CtStateBitESTABLISHED), Xor: []byte{0, 0, 0, 0}},
		&expr.Cmp{Op: expr.CmpOpNeq, Register: 1, Data: []byte{0, 0, 0, 0}},
		&expr.Ct{Register: 1, Key: expr.CtKeyDIRECTION}, &expr.Cmp{Op: expr.CmpOpEq, Register: 1, Data: []byte{1}},
		&expr.Verdict{Kind: expr.VerdictReturn},
	}}
}

// Serialize the kernel-decoded expressions instead of trusting userdata alone.
// Length framing prevents distinct expression sequences comparing equal.
func tailnovaExprKey(rule *nftables.Rule) (string, error) {
	var key []byte
	for _, e := range rule.Exprs {
		data, err := expr.Marshal(byte(rule.Table.Family), e)
		if err != nil {
			return "", err
		}
		key = binary.BigEndian.AppendUint32(key, uint32(len(data)))
		key = append(key, data...)
	}
	return string(key), nil
}
