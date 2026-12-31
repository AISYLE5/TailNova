// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"net/netip"
	"slices"
	"sync"
)

// A single applied state generation with broadcast invalidation for every
// foreground watcher. The cached rules avoid reparsing on every route event.
type bypassState struct {
	sync.Mutex
	value        result
	changed      chan struct{}
	rules        []RuleSpec
	invalidRules bool
}

func (p *bypassState) watch() <-chan struct{} {
	p.Lock()
	defer p.Unlock()
	if p.changed == nil {
		p.changed = make(chan struct{})
	}
	return p.changed
}
func (p *bypassState) snapshot() result { p.Lock(); defer p.Unlock(); return p.value }
func (p *bypassState) relevant(prefixes []netip.Prefix) bool {
	p.Lock()
	defer p.Unlock()
	return p.value.Generation == 0 || p.invalidRules || RouteEventRelevant(p.rules, prefixes)
}
func (p *bypassState) enabled() bool {
	p.Lock()
	defer p.Unlock()
	return p.invalidRules || HasEnabled(p.rules)
}
func (p *bypassState) publish(v result, err error) result {
	v.OK = err == nil
	if err != nil {
		v.Error = err.Error()
		v.States = slices.Clone(v.States)
		for i, state := range v.States {
			if state == "active" {
				v.States[i] = "error"
			}
		}
		v.Active = 0
	}
	p.Lock()
	defer p.Unlock()
	old := p.value
	if old.Generation != 0 && v.Scope == old.Scope && v.Session == old.Session && v.Config == old.Config && v.Error == old.Error && v.OK == old.OK && slices.Equal(v.States, old.States) {
		return old
	}
	if old.Generation == 0 || v.Config != old.Config {
		var parseErr error
		p.rules, parseErr = ParseRules(v.Config, "android")
		p.invalidRules = parseErr != nil
	}
	v.Generation = old.Generation + 1
	p.value = v
	if p.changed != nil {
		close(p.changed)
	}
	p.changed = make(chan struct{})
	return v
}
