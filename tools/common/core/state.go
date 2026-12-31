// SPDX-License-Identifier: BSD-3-Clause
// The private core's compact device capability contract. File sharing authority
// comes from upstream Taildrop; text retains its separate, stricter trust scope.
package tnstate

import (
	"errors"
	"net/netip"
	"runtime"
	"strconv"
	"strings"

	"tailscale.com/envknob/featureknob"
	"tailscale.com/feature/buildfeatures"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/net/netutil"
	"tailscale.com/tailcfg"
)

const Protocol = 1
const AppName = "tailnova-v1"

type PreferenceRequest struct {
	Account string `json:"account"`
	Session string `json:"session"`
	Key     string `json:"key"`
	Value   string `json:"value"`
}

func SubnetRoutes(value string) ([]netip.Prefix, error) {
	parts := strings.Split(strings.TrimSpace(value), ",")
	for i := range parts {
		parts[i] = strings.TrimSpace(parts[i])
	}
	routes, err := netutil.CalcAdvertiseRoutes(strings.Join(parts, ","), false)
	if err != nil {
		return nil, errors.New("set: invalid routes")
	}
	for _, p := range routes {
		if p.Bits() == 0 {
			return nil, errors.New("set: invalid routes")
		}
	}
	return routes, nil
}

var tailnetV4 = netip.MustParsePrefix("100.64.0.0/10")

func ValidNodeID(id string) bool {
	if len(id) < 1 || len(id) > 96 {
		return false
	}
	for _, c := range id {
		if !(c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '-' || c == '_') {
			return false
		}
	}
	return true
}
func PeerKey(owner tailcfg.UserID, id tailcfg.StableNodeID) string {
	if owner <= 0 || !ValidNodeID(string(id)) {
		return ""
	}
	return strconv.FormatInt(int64(owner), 10) + ":" + string(id)
}
func Identity(st *ipnstate.Status) string {
	if st == nil || st.Self == nil {
		return ""
	}
	return PeerKey(st.Self.UserID, st.Self.ID)
}
func TextAddress(p *ipnstate.PeerStatus) netip.Addr {
	if p != nil {
		for _, ip := range p.TailscaleIPs {
			if tailnetV4.Contains(ip) {
				return ip
			}
		}
	}
	return netip.Addr{}
}
func SupportedTextOS(os string) bool {
	switch strings.ToLower(os) {
	case "windows", "linux", "android":
		return true
	}
	return false
}

type Capability struct {
	File       bool
	Text       bool
	FileReason ipnstate.TaildropTargetStatus
	TextReason string
}

// Capabilities is derived from one status snapshot. It is display/admission
// information, not authorization to bypass the final upstream file-put policy.
func Capabilities(st *ipnstate.Status, p *ipnstate.PeerStatus) Capability {
	c := Capability{TextReason: "identity", FileReason: ipnstate.TaildropTargetNoPeerInfo}
	valid := func(p *ipnstate.PeerStatus) bool { return p != nil && p.UserID > 0 && ValidNodeID(string(p.ID)) }
	if st == nil || !valid(st.Self) || !valid(p) || p.ID == st.Self.ID {
		return c
	}
	c.FileReason = p.TaildropTarget
	if st.BackendState != "Running" {
		c.FileReason = ipnstate.TaildropTargetIpnStateNotRunning
		c.TextReason = "stopped"
		return c
	}
	if !st.Self.Online || !p.Online {
		c.FileReason = ipnstate.TaildropTargetOffline
		c.TextReason = "offline"
		return c
	}
	c.File = c.FileReason == ipnstate.TaildropTargetAvailable
	switch {
	case st.Self.IsTagged() || p.IsTagged():
		c.TextReason = "tagged"
	case st.Self.UserID != p.UserID:
		c.TextReason = "other-account"
	case !SupportedTextOS(p.OS):
		c.TextReason = "unsupported-os"
	case p.TailNovaTextProtocol != Protocol:
		c.TextReason = "unsupported-protocol"
	default:
		self, target := TextAddress(st.Self), TextAddress(p)
		if self.IsValid() && target.IsValid() && self != target {
			c.Text, c.TextReason = true, "ready"
		} else {
			c.TextReason = "no-ipv4"
		}
	}
	return c
}

type Peer struct {
	ID                 tailcfg.StableNodeID
	UserID             tailcfg.UserID
	HostName           string
	OS                 string
	Online             bool
	TailscaleIPs       []netip.Addr
	Tags               []string        `json:",omitempty"`
	ExitNodeOption     bool            `json:",omitempty"`
	CapMap             *map[string]any `json:",omitempty"`
	TaildropTarget     ipnstate.TaildropTargetStatus
	TailNovaFile       bool
	TailNovaText       bool
	TailNovaTextReason string
}
type User struct {
	LoginName string
}

// Report actual build/OS support, rather than guessing from the GUI's
// platform. Administrative and Tailnet policy checks still occur on mutation.
type NetworkCapabilities struct {
	SSH            bool `json:"ssh"`
	WebClient      bool `json:"webclient"`
	ProtocolBypass bool `json:"protocolBypass"`
}

func RuntimeCapabilities() NetworkCapabilities {
	return NetworkCapabilities{
		SSH:            buildfeatures.HasSSH && featureknob.CanRunTailscaleSSH() == nil,
		WebClient:      buildfeatures.HasWebClient,
		ProtocolBypass: runtime.GOOS == "linux" || runtime.GOOS == "android",
	}
}

// Compact retains only the fields consumed by the private desktop interface.
// No endpoint addresses, traffic counters, foreign user profile details or
// peer public keys cross this IPC boundary.
type Compact struct {
	TailNovaProtocol            int
	TailNovaSession             string
	TailNovaNetworkCapabilities NetworkCapabilities
	Version                     string
	BackendState                string
	HaveNodeKey                 bool
	Self                        *Peer
	Peer                        map[string]*Peer
	User                        map[string]User
}

func compactPeer(p *ipnstate.PeerStatus, c Capability, self bool) *Peer {
	if p == nil {
		return nil
	}
	v := &Peer{ID: p.ID, UserID: p.UserID, HostName: p.HostName, OS: p.OS, Online: p.Online, TailscaleIPs: p.TailscaleIPs, ExitNodeOption: p.ExitNodeOption, TaildropTarget: c.FileReason, TailNovaFile: c.File, TailNovaText: c.Text, TailNovaTextReason: c.TextReason}
	if p.IsTagged() {
		v.Tags = []string{"tagged"}
	}
	if self && p.CapMap != nil {
		m := make(map[string]any)
		for k := range p.CapMap {
			if k == "drive:share" || k == "drive:access" {
				m[string(k)] = nil
			}
		}
		v.CapMap = &m
	}
	return v
}
func Snapshot(st *ipnstate.Status, peers bool) Compact {
	if st == nil {
		return Compact{}
	}
	out := Compact{TailNovaProtocol: Protocol, TailNovaNetworkCapabilities: RuntimeCapabilities(), Version: st.Version, BackendState: st.BackendState, HaveNodeKey: st.HaveNodeKey, Self: compactPeer(st.Self, Capability{}, true), Peer: make(map[string]*Peer), User: make(map[string]User)}
	if st.Self != nil {
		if u, ok := st.User[st.Self.UserID]; ok {
			out.User[strconv.FormatInt(int64(st.Self.UserID), 10)] = User{u.LoginName}
		}
	}
	if !peers {
		return out
	}
	// Build only one map of stable identities. Deterministic JSON key
	// ordering is supplied by encoding/json; never sort peer public keys.
	self := Identity(st)
	duplicates := make(map[string]bool)
	for _, p := range st.Peer {
		if p == nil {
			continue
		}
		id := PeerKey(p.UserID, p.ID)
		if id == "" || id == self || duplicates[id] {
			continue
		}
		if _, exists := out.Peer[id]; exists {
			delete(out.Peer, id)
			duplicates[id] = true
			continue
		}
		c := Capabilities(st, p)
		out.Peer[id] = compactPeer(p, c, false)
	}

	return out
}

// PeerSnapshot has the same wire shape as a status snapshot with at most one
// authorized peer. A missing peer gives an empty map, not a new document type.
func PeerSnapshot(st *ipnstate.Status, p *ipnstate.PeerStatus) Compact {
	out := Snapshot(st, false)
	if p != nil {
		if id := PeerKey(p.UserID, p.ID); id != "" && id != Identity(st) {
			out.Peer[id] = compactPeer(p, Capabilities(st, p), false)
		}
	}
	return out
}
