// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import (
	"errors"
	"net/netip"
	"slices"

	"tailscale.com/ipn"
	"tailscale.com/util/syspolicy/pkey"
)

// Snapshot the same authoritative routes and administrative policy used by
// routerConfigLocked. No peer probes or changes to the account.
func (b *LocalBackend) TailNovaBypassEnvironment() (profile, session string, running, exit, managed bool, protected []netip.Prefix) {
	b.mu.Lock()
	defer b.mu.Unlock()
	session = b.tailnovaSessionLocked()
	if p := b.pm.CurrentProfile(); p.Valid() {
		profile = string(p.ID())
	}
	prefs := b.sanitizedPrefsLocked()
	if !prefs.Valid() {
		return profile, session, false, false, true, nil
	}
	running = profile != "" && b.state == ipn.Running && prefs.WantRunning()
	exit = prefs.ExitNodeID() != "" || prefs.ExitNodeIP().IsValid()
	locked, err := b.polc.HasAnyOf(pkey.ExitNodeID, pkey.ExitNodeIP)
	managed = b.isConfigLocked_Locked() || err != nil || locked
	protected = slices.Clone(b.currentNode().osRoutes())
	if nm := b.currentNode().NetMap(); nm != nil {
		for vip := range nm.GetIPVIPServiceMap() {
			protected = append(protected, netip.PrefixFrom(vip, vip.BitLen()))
		}
	}
	if f, ok := b.extHost.hooks.ExtraRouterConfigRoutes.GetOk(); ok {
		protected = f().AppendTo(protected)
	}
	return
}

// Commit the durable per-profile file while the selected LocalBackend
// identity and session cannot change. Only explicit user edits use this lock.
func (b *LocalBackend) TailNovaBypassCommit(profile, session string, commit func() error) error {
	b.mu.Lock()
	defer b.mu.Unlock()
	if profile == "" || profile != string(b.pm.CurrentProfile().ID()) || session == "" || session != b.tailnovaSessionLocked() {
		return errors.New("bypass profile changed")
	}
	return commit()
}
