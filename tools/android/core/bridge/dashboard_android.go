// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"cmp"
	"encoding/json"
	"io"
	"net/netip"
	"slices"
	"strings"
	"time"

	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/tnstate"
	"tailscale.com/version"
)

type dashboardPeer struct {
	ID       string       `json:"id"`
	Key      string       `json:"key"`
	File     bool         `json:"file"`
	Text     bool         `json:"text"`
	Host     string       `json:"host"`
	OS       string       `json:"os"`
	Online   bool         `json:"online"`
	IPs      []netip.Addr `json:"ips"`
	LastSeen string       `json:"lastSeen"`
}

type dashboardExitNode struct {
	ID     string `json:"id"`
	Host   string `json:"host"`
	IP     string `json:"ip"`
	IPv6   string `json:"ipv6"`
	Online bool   `json:"online"`
}

// Stable compact keys, not public keys, determine the wire order.
func dashboardPeers(st *ipnstate.Status) ([]dashboardPeer, []dashboardExitNode) {
	peers := make([]dashboardPeer, 0, len(st.Peer))
	nodes := make([]dashboardExitNode, 0)
	// Resolve each stable key once and leave ambiguous IDs out of the list.
	unique := make(map[string]*ipnstate.PeerStatus, len(st.Peer))
	self := tnstate.Identity(st)
	for _, n := range st.Peer {
		if n == nil {
			continue
		}
		if n.ID != "" && n.ExitNodeOption {
			node := dashboardExitNode{ID: string(n.ID), Host: n.HostName, Online: n.Online}
			for _, addr := range n.TailscaleIPs {
				if addr.Is4() && node.IP == "" {
					node.IP = addr.String()
				} else if addr.Is6() && node.IPv6 == "" {
					node.IPv6 = addr.String()
				}
			}
			if node.IP == "" {
				node.IP = node.IPv6
			}
			nodes = append(nodes, node)
		}
		id := tnstate.PeerKey(n.UserID, n.ID)
		if id == "" || id == self {
			continue
		}
		if _, exists := unique[id]; exists {
			unique[id] = nil
		} else {
			unique[id] = n
		}
	}
	for id, n := range unique {
		if n == nil {
			continue
		}
		c := tnstate.Capabilities(st, n)
		p := dashboardPeer{ID: string(n.ID), Key: id, File: c.File, Text: c.Text, Host: n.HostName, OS: n.OS, Online: n.Online, IPs: n.TailscaleIPs}
		if !n.Online && !n.LastSeen.IsZero() {
			p.LastSeen = n.LastSeen.UTC().Format(time.RFC3339Nano)
		}
		peers = append(peers, p)
	}
	slices.SortFunc(peers, func(a, b dashboardPeer) int { return cmp.Compare(a.Key, b.Key) })
	slices.SortFunc(nodes, func(a, b dashboardExitNode) int { return cmp.Compare(a.ID, b.ID) })
	return peers, nodes
}

func networkDocument(prefs ipn.PrefsView, nodes []dashboardExitNode) document {
	routes := make([]string, 0, prefs.AdvertiseRoutes().Len())
	for _, route := range prefs.AdvertiseRoutes().All() {
		if route.Bits() != 0 {
			routes = append(routes, route.String())
		}
	}
	ip := ""
	if prefs.ExitNodeIP().IsValid() {
		ip = prefs.ExitNodeIP().String()
	}
	return document{"exitNodeID": prefs.ExitNodeID(), "exitNodeIP": ip,
		"autoExitNode": prefs.AutoExitNode(), "advertiseRoutes": routes, "exitNodes": nodes}
}

func (s *service) dashboard(w io.Writer, meta []string) bool {
	st, prefs, session := s.lb.TailNovaStatusSnapshot(true, true)
	if !prefs.Valid() {
		return false
	}
	peers, nodes := dashboardPeers(st)
	doc := map[string]any{"ok": true, "abi": abi, "daemon": "running", "bridge": true,
		"supervisor": meta[0], "udpPort": meta[1], "adbPort": meta[2], "module": meta[3],
		"backend": st.BackendState, "version": version.Short(), "protocol": tnstate.Protocol, "session": session, "exitNode": nil, "self": map[string]any{}, "tailnet": map[string]string{},
		"prefs": map[string]bool{"accept-routes": prefs.RouteAll(), "shields-up": prefs.ShieldsUp(), "run-ssh": prefs.RunSSH(), "run-webclient": prefs.RunWebClient(),
			"accept-dns": prefs.CorpDNS(), "exit-node-allow-lan-access": prefs.ExitNodeAllowLANAccess(), "advertise-exit-node": prefs.AdvertisesExitNode()},
		"network": networkDocument(prefs, nodes), "networkCapabilities": tnstate.RuntimeCapabilities()}
	scope, generation := s.bypassVersion()
	doc["bypassScope"], doc["bypassGeneration"] = scope, generation
	saved, err := readReceiveSetting(home + "/taildrop.dir")
	if err == nil {
		doc["receiveDir"] = receivePath(saved)
	}
	cachedRelease(doc)
	if t := st.CurrentTailnet; t != nil {
		doc["tailnet"] = map[string]string{"name": t.Name}
	}
	if n := st.Self; n != nil {
		host, _, _ := strings.Cut(n.DNSName, ".")
		if host == "" {
			host = n.HostName
		}
		doc["self"] = map[string]any{"host": host, "online": n.Online, "tailscaleIPs": n.TailscaleIPs}
		doc["account"] = tnstate.Identity(st)
	}
	if x := st.ExitNodeStatus; x != nil {
		ip := ""
		if len(x.TailscaleIPs) > 0 {
			ip = x.TailscaleIPs[0].Addr().String()
		}
		doc["exitNode"] = map[string]any{"id": x.ID, "online": x.Online, "ip": ip}
	}
	doc["peers"] = peers
	return json.NewEncoder(w).Encode(doc) == nil
}
