// SPDX-License-Identifier: BSD-3-Clause
package localapi

import (
	"encoding/json"
	"errors"
	"io"
	"net/http"

	"tailscale.com/ipn/ipnlocal"
	"tailscale.com/tnstate"
)

func init() {
	Register("tailnova-prefs", (*Handler).serveTailNovaPrefs)
	Register("tailnova-logout", (*Handler).serveTailNovaLogout)
}

// Both account mutations require a complete, bounded, strictly typed request.
func (h *Handler) tailnovaWriteBody(w http.ResponseWriter, r *http.Request, req any, limit int64, denied, invalid string) bool {
	if r.Method != http.MethodPost {
		http.Error(w, "want POST", http.StatusMethodNotAllowed)
		return false
	}
	if !h.PermitWrite {
		http.Error(w, denied, http.StatusForbidden)
		return false
	}
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, limit))
	dec.DisallowUnknownFields()
	if err := dec.Decode(req); err != nil || dec.Decode(new(any)) != io.EOF {
		http.Error(w, invalid, http.StatusBadRequest)
		return false
	}
	return true
}

func (h *Handler) serveTailNovaPrefs(w http.ResponseWriter, r *http.Request) {
	var req tnstate.PreferenceRequest
	if !h.tailnovaWriteBody(w, r, &req, 32768, "prefs write access denied", "invalid preference") {
		return
	}
	err := h.b.TailNovaEditPreference(h.Actor, req.Account, req.Session, req.Key, req.Value)
	if err != nil {
		if errors.Is(err, ipnlocal.ErrTailNovaSession) {
			http.Error(w, err.Error(), http.StatusConflict)
		} else {
			http.Error(w, err.Error(), http.StatusBadRequest)
		}
		return
	}
	w.Header().Set("Content-Type", "application/json")
	io.WriteString(w, "{}\n")
}

func (h *Handler) serveTailNovaLogout(w http.ResponseWriter, r *http.Request) {
	var req struct {
		Account string `json:"account"`
		Session string `json:"session"`
	}
	if !h.tailnovaWriteBody(w, r, &req, 1024, "account write access denied", "invalid account request") {
		return
	}
	err := h.b.Logout(r.Context(), h.Actor, req.Account, req.Session)
	if errors.Is(err, ipnlocal.ErrTailNovaSession) {
		http.Error(w, "TailNova account or session changed", http.StatusConflict)
		return
	}
	if err != nil {
		http.Error(w, "logout failed", http.StatusBadRequest)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	io.WriteString(w, "{}\n")
}
