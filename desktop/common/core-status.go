// SPDX-License-Identifier: BSD-3-Clause
package localapi

import (
	"encoding/json"
	"net/http"
	"net/netip"
	"net/url"
	"strconv"
	"strings"

	"tailscale.com/tnstate"
)

func init() {
	Register("tailnova-status", (*Handler).serveTailNovaStatus)
	Register("tailnova-peer", (*Handler).serveTailNovaPeer)
}

func (h *Handler) serveTailNovaStatus(w http.ResponseWriter, r *http.Request) {
	if !h.PermitRead {
		http.Error(w, "status access denied", http.StatusForbidden)
		return
	}
	if r.Method != "GET" {
		http.Error(w, "want GET", http.StatusMethodNotAllowed)
		return
	}
	peers := r.FormValue("peers") != "false"
	wantPrefs := r.FormValue("prefs") == "true"
	st, prefs, session := h.b.TailNovaStatusSnapshot(peers, wantPrefs)
	compact := tnstate.Snapshot(st, peers)
	compact.TailNovaSession = session
	out := struct {
		tnstate.Compact
		TailNovaBypassStates   []string `json:",omitempty"`
		TailNovaBypassSnapshot string   `json:",omitempty"`
		Prefs                  any      `json:",omitempty"`
	}{Compact: compact, TailNovaBypassStates: st.TailNovaBypassStates, TailNovaBypassSnapshot: st.TailNovaBypassSnapshot}
	if wantPrefs {
		out.Prefs = h.tailnovaDrivePrefs(prefs)
	}
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(out)
}

// The private clients need one current authorized peer at handshake time, not
// a complete device list or cached GUI data.
func (h *Handler) serveTailNovaPeer(w http.ResponseWriter, r *http.Request) {
	if !h.PermitRead {
		http.Error(w, "status access denied", http.StatusForbidden)
		return
	}
	if r.Method != http.MethodGet {
		http.Error(w, "want GET", http.StatusMethodNotAllowed)
		return
	}
	q, err := url.ParseQuery(r.URL.RawQuery)
	if err != nil || len(q) != 1 {
		http.Error(w, "want one peer key or IPv4", http.StatusBadRequest)
		return
	}
	var target, bound string
	var source netip.Addr
	switch {
	case len(q["key"]) == 1:
		bound = q.Get("key")
		var owner string
		var ok bool
		owner, target, ok = strings.Cut(bound, ":")
		id, err := strconv.ParseInt(owner, 10, 64)
		if !ok || err != nil || id <= 0 || owner != strconv.FormatInt(id, 10) || !tnstate.ValidNodeID(target) {
			http.Error(w, "invalid peer key", http.StatusBadRequest)
			return
		}
	case len(q["ip"]) == 1:
		source, err = netip.ParseAddr(q.Get("ip"))
		if err != nil || !source.Is4() {
			http.Error(w, "invalid IPv4", http.StatusBadRequest)
			return
		}
	default:
		http.Error(w, "want one peer key or IPv4", http.StatusBadRequest)
		return
	}
	st, peer, session := h.b.TailNovaTransferPeer(target, source)
	if peer != nil && (bound != "" && tnstate.PeerKey(peer.UserID, peer.ID) != bound || source.IsValid() && tnstate.TextAddress(peer) != source) {
		peer = nil
	}
	out := tnstate.PeerSnapshot(st, peer)
	out.TailNovaSession = session
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(out)
}
