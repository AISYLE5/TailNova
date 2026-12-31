// SPDX-License-Identifier: BSD-3-Clause
//go:build windows

package wf

import (
	"github.com/tailscale/wf"
	"tailscale.com/tnpolicy"
)

// A destination exclusion with a fixed egress must not leak through another
// physical interface if Windows' route changes before reconciliation. The
// tunnel and daemon retain upstream higher-priority permits. New restrictive
// filters are added before stale filters are removed.
func (f *Firewall) UpdateTailNovaFixedRoutes(specs []bridge.WinFirewallSpec) error {
	if f.tailnovaFixed == nil {
		f.tailnovaFixed = map[bridge.WinFirewallSpec][]*wf.Rule{}
	}
	want := map[bridge.WinFirewallSpec]bool{}
	for _, s := range specs {
		want[s] = true
		if _, ok := f.tailnovaFixed[s]; ok {
			continue
		}
		p := protocolV6
		if s.Destination.Addr().Is4() {
			p = protocolV4
		}
		conditions := []*wf.Match{{Field: wf.FieldIPRemoteAddress, Op: wf.MatchTypeEqual, Value: s.Destination}, {Field: wf.FieldIPLocalInterface, Op: wf.MatchTypeNotEqual, Value: s.LUID}}
		rules, e := f.addRules("TailNova fixed interface "+s.Destination.String(), weightKnownTraffic+1, conditions, wf.ActionBlock, p, directionBoth)
		if e != nil {
			return e
		}
		f.tailnovaFixed[s] = rules
	}
	for s, rules := range f.tailnovaFixed {
		if want[s] {
			continue
		}
		for _, r := range rules {
			if e := f.session.DeleteRule(r.ID); e != nil {
				return e
			}
		}
		delete(f.tailnovaFixed, s)
	}
	return nil
}
