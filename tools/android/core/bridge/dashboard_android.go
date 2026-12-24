// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/netip"
	"strings"
	"syscall"
	"time"

	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/util/cmpver"
	"tailscale.com/version"
)

// Verify both route and rule for each TUN family with an online destination.
// An unavailable dump is inconclusive and must not trigger a restart.
func table52(family, index int) (bool, error) {
	for _, op := range []int{syscall.RTM_GETRULE, syscall.RTM_GETROUTE} {
		raw, err := syscall.NetlinkRIB(op, family)
		if err != nil {
			return false, err
		}
		msgs, err := syscall.ParseNetlinkMessage(raw)
		if err != nil {
			return false, err
		}
		found := false
		for _, m := range msgs {
			if len(m.Data) < 12 || int(m.Data[0]) != family || (m.Header.Type != syscall.RTM_NEWRULE && m.Header.Type != syscall.RTM_NEWROUTE) {
				continue
			}
			fields, err := attrs(m)
			if err != nil {
				return false, err
			}
			if table(m.Data, fields[fraTable]) != 52 {
				continue
			}
			if op == syscall.RTM_GETRULE || num(fields[syscall.RTA_OIF]) == uint32(index) {
				found = true
				break
			}
		}
		if !found {
			return false, nil
		}
	}
	return true, nil
}

func health(st *ipnstate.Status) string {
	if st.BackendState != "Running" {
		return "inactive"
	}
	if st.Self == nil || !st.Self.Online {
		return "offline"
	}
	dev, err := net.InterfaceByName("tailscale0")
	if err != nil || dev.Flags&net.FlagUp == 0 {
		return "tun"
	}
	var v4, v6 bool
	for _, p := range st.Peer {
		if !p.Online {
			continue
		}
		for _, ip := range p.TailscaleIPs {
			v4 = v4 || ip.Is4()
			v6 = v6 || ip.Is6()
		}
		if v4 && v6 {
			break
		}
	}
	for _, ip := range st.Self.TailscaleIPs {
		family, fault := syscall.AF_INET, "route4"
		if ip.Is6() {
			family, fault = syscall.AF_INET6, "route6"
			if !v6 {
				continue
			}
		} else if !v4 {
			continue
		}
		if ok, err := table52(family, dev.Index); err != nil {
			return "unknown"
		} else if !ok {
			return fault
		}
	}
	return "ok"
}

func (s *service) probe() string {
	ctx, cancel := context.WithTimeout(context.Background(), 6*time.Second)
	defer cancel()
	st, err := s.client.StatusWithoutPeers(ctx)
	if err != nil {
		return "localapi"
	}
	if st.BackendState != "Running" || st.Self == nil || !st.Self.Online {
		return health(st)
	}
	return health(s.lb.Status())
}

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

// Build the network-page snapshot from actual daemon preferences and only
// peers which the control plane advertises as available exit nodes.
func networkDocument(st *ipnstate.Status, prefs ipn.PrefsView) document {
	routes := make([]string, 0, prefs.AdvertiseRoutes().Len())
	for _, route := range prefs.AdvertiseRoutes().All() {
		if route.Bits() != 0 {
			routes = append(routes, route.String())
		}
	}
	nodes := make([]document, 0)
	for _, key := range st.Peers() {
		p := st.Peer[key]
		if p == nil || p.ID == "" || !p.ExitNodeOption {
			continue
		}
		ip := ""
		if len(p.TailscaleIPs) > 0 {
			ip = p.TailscaleIPs[0].String()
		}
		nodes = append(nodes, document{"id": p.ID, "host": p.HostName, "ip": ip, "online": p.Online})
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
	state := health(st)
	doc := map[string]any{"ok": true, "daemon": "running", "health": state, "bridge": true,
		"supervisor": meta[0], "udpPort": meta[1], "adbPort": meta[2], "module": meta[3],
		"backend": st.BackendState, "version": version.Short(), "exitNode": nil, "self": map[string]any{}, "tailnet": map[string]string{},
		"prefs": map[string]bool{"accept-routes": prefs.RouteAll(), "shields-up": prefs.ShieldsUp(), "run-ssh": prefs.RunSSH(), "run-webclient": prefs.RunWebClient(),
			"accept-dns": prefs.CorpDNS(), "exit-node-allow-lan-access": prefs.ExitNodeAllowLANAccess(), "advertise-exit-node": prefs.AdvertisesExitNode()},
		"network": networkDocument(st, prefs)}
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
	peers := make([]dashboardPeer, 0, len(st.Peer))
	for _, key := range st.Peers() {
		n := st.Peer[key]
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
			p.Link = "direct"
			p.Direct = true
		case n.PeerRelay != "":
			p.Link = "peer"
			p.Relay = n.PeerRelay
		case n.Relay != "":
			p.Link = "derp"
			p.Relay = n.Relay
		default:
			p.Link = "unknown"
		}
		peers = append(peers, p)
	}
	doc["peers"] = peers
	return json.NewEncoder(w).Encode(doc) == nil
}
