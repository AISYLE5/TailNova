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

const (
	family4 uint8 = 1 << iota
	family6
)

func peerFamilies(p *ipnstate.PeerStatus) uint8 {
	var families uint8
	if p != nil && p.Online {
		for _, ip := range p.TailscaleIPs {
			if ip.Is4() {
				families |= family4
			}
			if ip.Is6() {
				families |= family6
			}
		}
	}
	return families
}

func healthRequirements(st *ipnstate.Status, peers uint8) healthKey {
	if st.BackendState != "Running" {
		return healthKey{state: "inactive"}
	}
	if st.Self == nil || !st.Self.Online {
		return healthKey{state: "offline"}
	}
	return healthKey{state: "Running", families: peerFamilies(st.Self) & peers}
}

// Actual health inspection, distinct from generating a dashboard document.
func inspectHealth(k healthKey) string {
	if k.state != "Running" {
		return k.state
	}
	dev, err := net.InterfaceByName("tailscale0")
	if err != nil || dev.Flags&net.FlagUp == 0 {
		return "tun"
	}
	for _, entry := range []struct {
		bit    uint8
		family int
		fault  string
	}{
		{family4, syscall.AF_INET, "route4"},
		{family6, syscall.AF_INET6, "route6"},
	} {
		if k.families&entry.bit == 0 {
			continue
		}
		if ok, err := table52(entry.family, dev.Index); err != nil {
			return "unknown"
		} else if !ok {
			return entry.fault
		}
	}
	return "ok"
}

func (s *service) currentHealth(st *ipnstate.Status, families uint8, force bool) string {
	k := healthRequirements(st, families)
	return s.health.measure(k, force, time.Now(), func() string { return inspectHealth(k) })
}

func (s *service) probe() string {
	ctx, cancel := context.WithTimeout(context.Background(), 6*time.Second)
	defer cancel()
	st, err := s.client.StatusWithoutPeers(ctx)
	if err != nil {
		return s.health.measure(healthKey{state: "localapi"}, true, time.Now(), func() string { return "localapi" })
	}
	var families uint8
	if st.BackendState == "Running" && st.Self != nil && st.Self.Online {
		st = s.lb.Status()
		for _, p := range st.Peer {
			families |= peerFamilies(p)
			if families == family4|family6 {
				break
			}
		}
	}
	return s.currentHealth(st, families, true)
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

// Generate both peer views from the same stable ordering and calculate the
// online address families needed by the route health probe in that pass.
func dashboardPeers(st *ipnstate.Status) ([]dashboardPeer, []document, uint8) {
	peers := make([]dashboardPeer, 0, len(st.Peer))
	nodes := make([]document, 0)
	var families uint8
	for _, key := range st.Peers() {
		n := st.Peer[key]
		if n == nil {
			continue
		}
		families |= peerFamilies(n)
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
	return peers, nodes, families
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

func (s *service) dashboard(w io.Writer, meta []string, force bool) bool {
	st := s.lb.Status()
	prefs := s.lb.Prefs()
	if !prefs.Valid() {
		return false
	}
	peers, nodes, families := dashboardPeers(st)
	state := s.currentHealth(st, families, force)
	doc := map[string]any{"ok": true, "daemon": "running", "health": state, "bridge": true,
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
