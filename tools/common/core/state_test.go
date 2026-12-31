// SPDX-License-Identifier: BSD-3-Clause
package tnstate

import (
	"encoding/json"
	"fmt"
	"net/netip"
	"testing"

	"tailscale.com/ipn/ipnstate"
	"tailscale.com/tailcfg"
	"tailscale.com/types/key"
	"tailscale.com/types/views"
)

func peer(id string, owner tailcfg.UserID, os, ip string) *ipnstate.PeerStatus {
	return &ipnstate.PeerStatus{ID: tailcfg.StableNodeID(id), UserID: owner, OS: os, Online: true, TailNovaTextProtocol: Protocol, TailscaleIPs: []netip.Addr{netip.MustParseAddr(ip)}, TaildropTarget: ipnstate.TaildropTargetAvailable}
}
func TestTailNovaStateCapabilities(t *testing.T) {
	st := &ipnstate.Status{BackendState: "Running", Self: peer("self", 1, "linux", "100.101.1.1")}
	for _, x := range []struct {
		p          *ipnstate.PeerStatus
		file, text bool
		reason     string
	}{
		{peer("one", 1, "android", "100.101.1.2"), true, true, "ready"},
		{peer("two", 2, "linux", "100.101.1.3"), true, false, "other-account"},
		{peer("three", 1, "ios", "100.101.1.4"), true, false, "unsupported-os"},
		{peer("four", 1, "linux", "fd7a:115c:a1e0::4"), true, false, "no-ipv4"},
		{peer("same-address", 1, "linux", "100.101.1.1"), true, false, "no-ipv4"},
		{peer("bad:id", 1, "linux", "100.101.1.7"), false, false, "identity"},
		{nil, false, false, "identity"},
	} {
		c := Capabilities(st, x.p)
		if c.File != x.file || c.Text != x.text || c.TextReason != x.reason {
			t.Fatal(x.p, c)
		}
	}
	otherProtocol := peer("other-protocol", 1, "linux", "100.101.1.6")
	for _, protocol := range []int{0, 2, 3, 4, 5} {
		otherProtocol.TailNovaTextProtocol = protocol
		if c := Capabilities(st, otherProtocol); !c.File || c.Text || c.TextReason != "unsupported-protocol" {
			t.Fatal(protocol, c)
		}
	}
	other := peer("tag", 2, "linux", "100.101.1.5")
	tags := views.SliceOf([]string{"tag:test"})
	other.Tags = &tags
	if c := Capabilities(st, other); !c.File || c.Text || c.TextReason != "tagged" {
		t.Fatal(c)
	}
	other.Online = false
	if c := Capabilities(st, other); c.File || c.Text || c.FileReason != ipnstate.TaildropTargetOffline {
		t.Fatal(c)
	}
	other.Online = true
	other.TaildropTarget = ipnstate.TaildropTargetMissingCap
	if c := Capabilities(st, other); c.File {
		t.Fatal(c)
	}
}
func TestTailNovaStateCompact(t *testing.T) {
	st := &ipnstate.Status{Version: "1.2.3", BackendState: "Running", Self: peer("self", 1, "linux", "100.101.1.1"),
		Peer: map[key.NodePublic]*ipnstate.PeerStatus{}, User: map[tailcfg.UserID]tailcfg.UserProfile{
			1: {LoginName: "owner@example.test"}, 2: {LoginName: "other@example.test"},
		}}
	p := peer("foreign", 2, "linux", "fd7a:115c:a1e0::1")
	st.Peer[key.NewNode().Public()] = p
	out := Snapshot(st, true)
	b, _ := json.Marshal(out)
	if len(out.Peer) != 1 || len(out.User) != 1 || !out.Peer["2:foreign"].TailNovaFile || out.Peer["2:foreign"].TailNovaText || len(b) == 0 {
		t.Fatal(out)
	}
	var wire struct {
		TailNovaProtocol            int
		TailNovaNetworkCapabilities map[string]bool
	}
	if err := json.Unmarshal(b, &wire); err != nil || wire.TailNovaProtocol != 1 || len(wire.TailNovaNetworkCapabilities) != 3 {
		t.Fatal("capability wire shape", wire, err)
	}
	for _, name := range []string{"ssh", "webclient", "protocolBypass"} {
		if _, ok := wire.TailNovaNetworkCapabilities[name]; !ok {
			t.Fatal("missing capability", name)
		}
	}
	if len(Snapshot(st, false).Peer) != 0 {
		t.Fatal("light snapshot includes peers")
	}
	st.Peer[key.NewNode().Public()] = p
	if len(Snapshot(st, true).Peer) != 0 {
		t.Fatal("ambiguous duplicate target exposed")
	}
}

func TestTailNovaStateSingleCompactPeer(t *testing.T) {
	self := peer("self", 1, "linux", "100.64.0.1")
	p := peer("target", 1, "windows", "100.64.0.2")
	st := &ipnstate.Status{BackendState: "Running", Self: self}
	out := PeerSnapshot(st, p)
	if len(out.Peer) != 1 || !out.Peer["1:target"].TailNovaText || !out.Peer["1:target"].TailNovaFile {
		t.Fatal(out)
	}
	if len(PeerSnapshot(st, self).Peer) != 0 || len(PeerSnapshot(st, nil).Peer) != 0 {
		t.Fatal("returned invalid or self peer")
	}
	p.UserID = 2
	if v := PeerSnapshot(st, p).Peer["2:target"]; v == nil || v.TailNovaText || !v.TailNovaFile {
		t.Fatal(v)
	}
}

// Measure allocation and serialization cost of the actual compact wire model.
// The single-peer case assumes the backend already looked up the indexed node.
func BenchmarkTailNovaStateCompact(b *testing.B) {
	st := &ipnstate.Status{BackendState: "Running", Self: peer("self", 1, "linux", "100.64.0.1"), Peer: make(map[key.NodePublic]*ipnstate.PeerStatus, 1000)}
	selected := peer("selected", 1, "linux", "100.64.0.2")
	st.Peer[key.NewNode().Public()] = selected
	for i := 1; i < 1000; i++ {
		st.Peer[key.NewNode().Public()] = peer(fmt.Sprintf("peer-%d", i), 1, "linux", "100.64.0.2")
	}
	for _, sample := range []struct {
		name string
		read func() Compact
	}{{"full-1000", func() Compact { return Snapshot(st, true) }}, {"single-1000", func() Compact { return PeerSnapshot(st, selected) }}} {
		b.Run(sample.name, func(b *testing.B) {
			b.ReportAllocs()
			for b.Loop() {
				if _, err := json.Marshal(sample.read()); err != nil {
					b.Fatal(err)
				}
			}
		})
	}
}
