// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"encoding/json"
	"fmt"
	"io"
	"net/netip"
	"strings"
	"time"

	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/util/cmpver"
	"tailscale.com/version"
)

type dashboardPeer struct {
	ID       string       `json:"id"`
	Host     string       `json:"host"`
	OS       string       `json:"os"`
	Online   bool         `json:"online"`
	Link     string       `json:"link"`
	Direct   bool         `json:"direct"`
	Relay    string       `json:"relay"`
	IPs      []netip.Addr `json:"ips"`
	LastSeen string       `json:"lastSeen"`
}

// Generate both peer views from the same stable ordering.
func dashboardPeers(st *ipnstate.Status) ([]dashboardPeer, []document) {
	peers := make([]dashboardPeer, 0, len(st.Peer))
	nodes := make([]document, 0)
	for _, key := range st.Peers() {
		n := st.Peer[key]
		if n == nil {
			continue
		}
		if n.ID != "" && n.ExitNodeOption {
			ip := ""
			if len(n.TailscaleIPs) > 0 {
				ip = n.TailscaleIPs[0].String()
			}
			nodes = append(nodes, document{"id": n.ID, "host": n.HostName, "ip": ip, "online": n.Online})
		}
		p := dashboardPeer{ID: string(n.ID), Host: n.HostName, OS: n.OS, Online: n.Online, IPs: n.TailscaleIPs}
		switch {
		case !n.Online:
			p.Link = "offline"
			if !n.LastSeen.IsZero() {
				p.LastSeen = n.LastSeen.UTC().Format(time.RFC3339Nano)
			}
		case !n.Active:
			p.Link = "idle"
		case n.CurAddr != "":
			p.Link, p.Direct = "direct", true
		case n.PeerRelay != "":
			p.Link, p.Relay = "peer", n.PeerRelay
		case n.Relay != "":
			p.Link, p.Relay = "derp", n.Relay
		default:
			p.Link = "unknown"
		}
		peers = append(peers, p)
	}
	return peers, nodes
}

func networkDocument(prefs ipn.PrefsView, nodes []document) document {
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
	st := s.lb.Status()
	prefs := s.lb.Prefs()
	if !prefs.Valid() {
		return false
	}
	peers, nodes := dashboardPeers(st)
	doc := map[string]any{"ok": true, "daemon": "running", "bridge": true,
		"supervisor": meta[0], "udpPort": meta[1], "adbPort": meta[2], "module": meta[3],
		"backend": st.BackendState, "version": version.Short(), "exitNode": nil, "self": map[string]any{}, "tailnet": map[string]string{},
		"prefs": map[string]bool{"accept-routes": prefs.RouteAll(), "shields-up": prefs.ShieldsUp(), "run-ssh": prefs.RunSSH(), "run-webclient": prefs.RunWebClient(),
			"accept-dns": prefs.CorpDNS(), "exit-node-allow-lan-access": prefs.ExitNodeAllowLANAccess(), "advertise-exit-node": prefs.AdvertisesExitNode()},
		"network": networkDocument(prefs, nodes)}
	if latest, _ := read(home + "/run/latest.version"); latest != "" && cmpver.Compare(latest, version.Short()) > 0 {
		doc["latest"] = latest
	}
	if t := st.CurrentTailnet; t != nil {
		doc["tailnet"] = map[string]string{"name": t.Name}
	}
	if n := st.Self; n != nil {
		host, _, _ := strings.Cut(n.DNSName, ".")
		if host == "" {
			host = n.HostName
		}
		doc["self"] = map[string]any{"host": host, "online": n.Online, "tailscaleIPs": n.TailscaleIPs}
		doc["account"] = fmt.Sprintf("%d:%s", n.UserID, n.ID)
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
