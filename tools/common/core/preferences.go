// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import (
	"errors"
	"strings"

	"tailscale.com/feature/buildfeatures"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnauth"
	"tailscale.com/net/tsaddr"
	"tailscale.com/tailcfg"
	"tailscale.com/tnstate"
)

var (
	ErrTailNovaPreference   = errors.New("invalid preference")
	ErrTailNovaExitConflict = errors.New("set: exit node conflict")
	ErrTailNovaExitNode     = errors.New("set: invalid exit node")
)

// One actor-aware compare-and-edit transaction. The profile/session check,
// construction of a masked edit (including dependent fields), and actual
// upstream policy/actor validation all take place under the same backend lock.
func (b *LocalBackend) TailNovaEditPreference(actor ipnauth.Actor, account, session, setting, value string) error {
	b.mu.Lock()
	defer b.mu.Unlock()
	if !b.tailnovaMatchLocked(account, session) {
		return ErrTailNovaSession
	}
	current := b.pm.CurrentPrefs()
	if !current.Valid() {
		return ErrTailNovaSession
	}
	var edit ipn.MaskedPrefs
	on := value == "true"
	if setting != "exit-node" && setting != "advertise-routes" && value != "true" && value != "false" {
		return ErrTailNovaPreference
	}
	switch setting {
	case "accept-routes":
		edit.RouteAll, edit.RouteAllSet = on, true
	case "accept-dns":
		edit.CorpDNS, edit.CorpDNSSet = on, true
	case "exit-node-allow-lan-access":
		edit.ExitNodeAllowLANAccess, edit.ExitNodeAllowLANAccessSet = on, true
	case "shields-up":
		edit.ShieldsUp, edit.ShieldsUpSet = on, true
	case "run-ssh":
		if on && !tnstate.RuntimeCapabilities().SSH {
			return ErrTailNovaPreference
		}
		edit.RunSSH, edit.RunSSHSet = on, true
	case "run-webclient":
		if on && !tnstate.RuntimeCapabilities().WebClient {
			return ErrTailNovaPreference
		}
		edit.RunWebClient, edit.RunWebClientSet = on, true
	case "exit-node":
		if value != "" {
			if !tnstate.ValidNodeID(value) || !buildfeatures.HasUseExitNode {
				return ErrTailNovaExitNode
			}
			nm := b.currentNode().NetMap()
			if nm == nil {
				return ErrTailNovaExitNode
			}
			p, ok := b.currentNode().PeerByStableID(tailcfg.StableNodeID(value))
			if !ok || !tsaddr.ContainsExitRoutes(p.AllowedIPs()) {
				return ErrTailNovaExitNode
			}
			if current.AdvertisesExitNode() {
				return ErrTailNovaExitConflict
			}
		}
		edit.ExitNodeID, edit.ExitNodeIDSet = tailcfg.StableNodeID(value), true
		edit.ExitNodeIPSet, edit.AutoExitNodeSet = true, true
	case "advertise-routes":
		if len(value) > 16384 || strings.IndexByte(value, 0) >= 0 {
			return ErrTailNovaPreference
		}
		routes, err := tailnovaSubnetRoutes(value, current.AdvertisesExitNode())
		if err != nil {
			return err
		}
		edit.AdvertiseRoutes, edit.AdvertiseRoutesSet = routes, true
	case "advertise-exit-node":
		if on && (current.ExitNodeID() != "" || current.ExitNodeIP().IsValid() || current.AutoExitNode() != "") {
			return ErrTailNovaExitConflict
		}
		copy := current.AsStruct()
		copy.SetAdvertiseExitNode(on)
		edit.AdvertiseRoutes, edit.AdvertiseRoutesSet = copy.AdvertiseRoutes, true
	default:
		return ErrTailNovaPreference
	}
	_, err := b.editPrefsLocked(actor, &edit)
	return err
}
