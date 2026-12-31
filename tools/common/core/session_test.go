// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import (
	"context"
	"errors"
	"net/netip"
	"testing"
	"time"

	"tailscale.com/hostinfo"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnauth"
	"tailscale.com/tailcfg"
	"tailscale.com/types/key"
	"tailscale.com/types/logger"
	"tailscale.com/types/netmap"
	"tailscale.com/util/eventbus/eventbustest"
)

func testTailNovaSession(b *LocalBackend) string {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.tailnovaSessionLocked()
}
func TestTailNovaSessionABA(t *testing.T) {
	for _, change := range []string{"state", "profile"} {
		t.Run(change, func(t *testing.T) {
			a := (&ipn.LoginProfile{ID: "a"}).View()
			pm := &profileManager{currentProfile: a, prefs: ipn.NewPrefs().View()}
			b := &LocalBackend{ctx: t.Context(), pm: pm, state: ipn.Running}
			b.currentNodeAtomic.Store(&nodeBackend{netMap: &netmap.NetworkMap{SelfNode: (&tailcfg.Node{StableID: "self", User: 1}).View()}})
			pm.StateChangeHook = b.tailnovaProfileChanged
			watcher := &watchSession{sessionID: "fixture", ctx: t.Context(), ch: make(chan *ipn.Notify, 4)}
			b.notifyWatchers = map[string]*watchSession{"fixture": watcher}
			const account = "1:self"
			old := testTailNovaSession(b)
			if len(old) != 32 || old != testTailNovaSession(b) || !b.TailNovaSessionMatches(account, old, true) {
				t.Fatal("invalid initial session", old)
			}
			ctx, stop, err := b.TailNovaRequestContext(t.Context(), account, old, true)
			if err != nil {
				t.Fatal(err)
			}
			defer stop()
			b.mu.Lock()
			if change == "profile" {
				pm.currentProfile = (&ipn.LoginProfile{ID: "b"}).View()
				pm.StateChangeHook(pm.currentProfile, pm.prefs, false)
				pm.currentProfile = a
				pm.StateChangeHook(a, pm.prefs, false)
			} else {
				b.tailnovaInvalidateSessionLocked()
				b.state = ipn.Stopped
				b.tailnovaInvalidateSessionLocked()
				b.state = ipn.Running
			}
			b.mu.Unlock()
			select {
			case <-ctx.Done():
			case <-time.After(time.Second):
				t.Fatal("old request remained live")
			}
			if testTailNovaSession(b) == old || b.TailNovaSessionMatches(account, old, true) {
				t.Fatal("ABA reused session")
			}
			select {
			case n := <-watcher.ch:
				if !n.TailNovaSessionChanged {
					t.Fatal("missing session invalidation", n)
				}
			default:
				t.Fatal("session invalidation not published")
			}
			if err := b.TailNovaEditPreference(ipnauth.Self, account, old, "shields-up", "true"); !errors.Is(err, ErrTailNovaSession) {
				t.Fatalf("stale preference accepted: %v", err)
			}
			if err := b.Logout(t.Context(), ipnauth.Self, account, old); !errors.Is(err, ErrTailNovaSession) {
				t.Fatalf("stale logout accepted: %v", err)
			}
		})
	}
}
func TestTailNovaPreferenceRoutes(t *testing.T) {
	for _, v := range []string{"0.0.0.0/0", "::/0", "192.168.1.1/24", "bad"} {
		if _, err := tailnovaSubnetRoutes(v, false); err == nil {
			t.Fatal("accepted invalid routes", v)
		}
	}
	p, err := tailnovaSubnetRoutes("192.168.1.0/24, fd12:3456::/64", true)
	if err != nil || len(p) != 4 {
		t.Fatal(p, err)
	}
	q, err := tailnovaSubnetRoutes("", true)
	if err != nil || len(q) != 2 {
		t.Fatal(q, err)
	}
}

func TestTailNovaStateSinglePeer(t *testing.T) {
	b := &LocalBackend{ctx: t.Context(), pm: &profileManager{currentProfile: (&ipn.LoginProfile{ID: "test"}).View(), prefs: ipn.NewPrefs().View()}, state: ipn.Running}
	nb := newNodeBackend(t.Context(), logger.Discard, eventbustest.NewBus(t))
	b.currentNodeAtomic.Store(nb)
	t.Cleanup(func() { nb.shutdown(context.Canceled) })
	now := time.Now().UTC()
	node := func(id tailcfg.NodeID, stable, ip string) tailcfg.NodeView {
		return (&tailcfg.Node{ID: id, StableID: tailcfg.StableNodeID(stable), User: 1,
			Key: key.NewNode().Public(), Addresses: []netip.Prefix{netip.MustParsePrefix(ip + "/32")},
			Hostinfo: (&tailcfg.Hostinfo{Hostname: stable, OS: "linux", App: "tailnova-v1"}).View(),
			Online:   new(true), LastSeen: &now}).View()
	}
	b.mu.Lock()
	b.currentNode().SetNetMap(&netmap.NetworkMap{SelfNode: node(1, "self", "100.64.0.1"), Peers: []tailcfg.NodeView{node(2, "selected", "100.64.0.2"), node(3, "other", "100.64.0.3")}})
	b.state = ipn.Running
	b.mu.Unlock()
	for _, request := range []struct {
		target string
		source netip.Addr
	}{{"selected", netip.Addr{}}, {"", netip.MustParseAddr("100.64.0.2")}} {
		st, p, session := b.TailNovaTransferPeer(request.target, request.source)
		if st.Self == nil || st.Self.ID != "self" || len(st.Peer) != 0 || p == nil || p.ID != "selected" || p.TailNovaTextProtocol != 1 || !p.LastSeen.Equal(now) || session != testTailNovaSession(b) {
			t.Fatal(st, p, session)
		}
	}
	if _, p, _ := b.TailNovaTransferPeer("missing", netip.Addr{}); p != nil {
		t.Fatal("unknown peer returned")
	}
}

// Verify the actual Hostinfo producer and the backend's exact recognition,
// independently of constants used by the capability model.
func TestTailNovaStateProtocolMarker(t *testing.T) {
	if app := hostinfo.New().App; app != "tailnova-v1" {
		t.Fatal("advertised Hostinfo App", app)
	}
	for _, test := range []struct {
		app      string
		protocol int
	}{
		{"tailnova-v1", 1},
		{"tailnova-v2", 0},
		{"tailnova-v4", 0},
		{"tailnova-v1x", 0},
		{"", 0},
	} {
		n := (&tailcfg.Node{Hostinfo: (&tailcfg.Hostinfo{App: test.app}).View()}).View()
		if got := tailnovaStatusPeer(n, false).TailNovaTextProtocol; got != test.protocol {
			t.Fatal(test, got)
		}
	}
}
