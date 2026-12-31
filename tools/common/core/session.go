// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"net/netip"

	"tailscale.com/feature/buildfeatures"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/net/tsaddr"
	"tailscale.com/tailcfg"
	"tailscale.com/tnstate"
	"tailscale.com/types/key"
	"tailscale.com/types/netmap"
	"tailscale.com/version"
)

var ErrTailNovaSession = errors.New("TailNova account or session changed")

type tailnovaSessionScope struct {
	profile ipn.ProfileID
	account string
	state   ipn.State
}

func tailnovaNetMapAccount(nm *netmap.NetworkMap) string {
	if nm == nil || !nm.SelfNode.Valid() {
		return ""
	}
	return tnstate.PeerKey(nm.SelfNode.User(), nm.SelfNode.StableID())
}

// Called with b.mu held, also from every private mutation. Unlike the account
// key, this opaque nonce is invalidated on backend/profile changes, including
// A -> B -> A. It is not an authorization credential.
func (b *LocalBackend) tailnovaSessionLocked() string {
	var profile ipn.ProfileID
	if p := b.pm.CurrentProfile(); p.Valid() {
		profile = p.ID()
	}
	scope := tailnovaSessionScope{profile, tailnovaNetMapAccount(b.currentNode().NetMap()), b.state}
	if b.tailnovaSessionToken == "" || b.tailnovaSessionScope != scope {
		b.tailnovaInvalidateSessionLocked()
		b.tailnovaSessionCtx, b.tailnovaSessionCancel = context.WithCancel(b.ctx)
		var token [16]byte
		rand.Read(token[:])
		b.tailnovaSessionToken = hex.EncodeToString(token[:])
		b.tailnovaSessionScope = scope
	}
	return b.tailnovaSessionToken
}

func (b *LocalBackend) tailnovaProfileChanged(profile ipn.LoginProfileView, _ ipn.PrefsView, _ bool) {
	if b.tailnovaSessionToken != "" && profile.ID() != b.tailnovaSessionScope.profile {
		b.tailnovaInvalidateSessionLocked()
	}
}

func (b *LocalBackend) tailnovaInvalidateSessionLocked() {
	if b.tailnovaSessionCancel == nil {
		return
	}
	b.tailnovaSessionCancel()
	b.tailnovaSessionToken = ""
	b.tailnovaSessionCancel = nil
	b.tailnovaSessionCtx = nil
	// Notify consumers before they can use the new scope. The next read waits
	// for b.mu and observes the completed profile/state transition.
	if len(b.notifyWatchers) != 0 {
		b.sendLocked(ipn.Notify{TailNovaSessionChanged: true})
	}
}

// Request lifetime follows both the caller and the backend's exact session.
// This revokes in-flight private transfers on a profile/state transition.
func (b *LocalBackend) TailNovaRequestContext(parent context.Context, account, session string, running bool) (context.Context, context.CancelFunc, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if (running && b.state != ipn.Running) || !b.tailnovaMatchLocked(account, session) {
		return nil, nil, ErrTailNovaSession
	}
	ctx, cancel := context.WithCancel(parent)
	stop := context.AfterFunc(b.tailnovaSessionCtx, cancel)
	return ctx, func() { stop(); cancel() }, nil
}

func (b *LocalBackend) tailnovaMatchLocked(account, session string) bool {
	return account != "" && session != "" && account == tailnovaNetMapAccount(b.currentNode().NetMap()) && session == b.tailnovaSessionLocked()
}
func (b *LocalBackend) TailNovaSessionMatches(account, session string, running bool) bool {
	b.mu.Lock()
	defer b.mu.Unlock()
	return (!running || b.state == ipn.Running) && b.tailnovaMatchLocked(account, session)
}

func tailnovaStatusPeer(p tailcfg.NodeView, self bool) *ipnstate.PeerStatus {
	if !p.Valid() {
		return nil
	}
	s := &ipnstate.PeerStatus{
		ID: p.StableID(), UserID: p.User(), DNSName: p.Name(), Online: p.Online().Get(), LastSeen: p.LastSeen().Get(),
		ExitNodeOption: buildfeatures.HasUseExitNode && tsaddr.ContainsExitRoutes(p.AllowedIPs()),
	}
	if hi := p.Hostinfo(); hi.Valid() {
		s.HostName, s.OS = hi.Hostname(), hi.OS()
		if hi.App() == tnstate.AppName {
			s.TailNovaTextProtocol = tnstate.Protocol
		}
	}
	if tags := p.Tags(); tags.Len() > 0 {
		s.Tags = &tags
	}
	for _, a := range p.Addresses().All() {
		if a.IsSingleIP() && tsaddr.IsTailscaleIP(a.Addr()) {
			s.TailscaleIPs = append(s.TailscaleIPs, a.Addr())
		}
	}
	if self {
		s.OS = version.OS()
		s.TailNovaTextProtocol = tnstate.Protocol
		s.CapMap = make(tailcfg.NodeCapMap, 2)
		for _, capability := range []tailcfg.NodeCapability{"drive:share", "drive:access"} {
			if p.CapMap().Contains(capability) {
				s.CapMap[capability] = nil
			}
		}
	}
	return s
}

// The same small self snapshot serves status, identity and single-peer queries.
func (b *LocalBackend) tailnovaIdentityLocked() *ipnstate.Status {
	st := &ipnstate.Status{
		Version: version.Short(), BackendState: b.state.String(), HaveNodeKey: b.hasNodeKeyLocked(),
	}
	if nm := b.currentNode().NetMap(); nm != nil {
		st.Self = tailnovaStatusPeer(nm.SelfNode, true)
		if st.Self != nil {
			st.Self.Online = b.health.GetInPollNetMap()
		}
	}
	return st
}

func (b *LocalBackend) tailnovaPeerLocked(cn *nodeBackend, p tailcfg.NodeView) *ipnstate.PeerStatus {
	s := tailnovaStatusPeer(p, false)
	if s != nil {
		for _, f := range b.extHost.Hooks().SetPeerStatus {
			f(s, p, cn)
		}
	}
	return s
}

// Snapshot only authoritative profile/netmap data, never WireGuard statistics.
// Prefs, self/account and session all come from the same backend lock.
func (b *LocalBackend) TailNovaStatusSnapshot(peers, prefs bool) (*ipnstate.Status, ipn.PrefsView, string) {
	b.mu.Lock()
	defer b.mu.Unlock()
	cn := b.currentNode()
	st := b.tailnovaIdentityLocked()
	var pv ipn.PrefsView
	if prefs {
		pv = b.sanitizedPrefsLocked()
	}
	if nm := cn.NetMap(); nm != nil {
		if up, ok := nm.UserProfiles[nm.User()]; ok {
			st.User = map[tailcfg.UserID]tailcfg.UserProfile{nm.User(): profileFromView(up)}
		}
		st.CurrentTailnet = &ipnstate.TailnetStatus{Name: nm.Domain}
		if id := b.pm.CurrentPrefs().ExitNodeID(); !id.IsZero() {
			if p, ok := cn.PeerByStableID(id); ok {
				st.ExitNodeStatus = &ipnstate.ExitNodeStatus{ID: id, Online: p.Online().Get(), TailscaleIPs: p.Addresses().AsSlice()}
			}
		}
		if peers {
			nodes := cn.Peers()
			st.Peer = make(map[key.NodePublic]*ipnstate.PeerStatus, len(nodes))
			for _, p := range nodes {
				if s := b.tailnovaPeerLocked(cn, p); s != nil {
					st.Peer[p.Key()] = s
				}
			}
		}
	}
	b.tailnovaAppendPlatformStateLocked(st)
	return st, pv, b.tailnovaSessionLocked()
}

// Kept here rather than on the API handler so all platform clients share
// exactly the same input and validation for exit/subnet settings.
func tailnovaSubnetRoutes(value string, advertiseExit bool) ([]netip.Prefix, error) {
	routes, err := tnstate.SubnetRoutes(value)
	if err != nil {
		return nil, err
	}
	p := ipn.Prefs{AdvertiseRoutes: routes}
	p.SetAdvertiseExitNode(advertiseExit)
	return p.AdvertiseRoutes, nil
}

// Resolve a single peer from the netmap's indexes, avoiding full status even
// on large tailnets. The small returned snapshot is consistent with the
// session and contains only the fields needed to authorize one transfer.
func (b *LocalBackend) TailNovaTransferPeer(target string, source netip.Addr) (*ipnstate.Status, *ipnstate.PeerStatus, string) {
	b.mu.Lock()
	defer b.mu.Unlock()
	st, session := b.tailnovaIdentityLocked(), b.tailnovaSessionLocked()
	cn := b.currentNode()
	if st.Self == nil {
		return st, nil, session
	}
	var p tailcfg.NodeView
	if target != "" {
		p, _ = cn.PeerByStableID(tailcfg.StableNodeID(target))
	} else if source.IsValid() {
		if id, found := cn.NodeByAddr(source); found {
			p, _ = cn.PeerByID(id)
		}
	}
	return st, b.tailnovaPeerLocked(cn, p), session
}
