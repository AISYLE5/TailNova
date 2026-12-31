// SPDX-License-Identifier: BSD-3-Clause
//go:build !ts_omit_drive

package localapi

import (
	"encoding/hex"
	"encoding/json"
	"errors"
	"net/http"
	"slices"

	"tailscale.com/drive"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnlocal"
	"tailscale.com/types/views"
)

// Ordinary UNIX actors may see only their own share metadata in every
// LocalAPI serialization, not just the dedicated shares endpoint.
func (h *Handler) tailnovaDriveOwner() string {
	if !drive.AllowShareAs() || h.Actor == nil {
		return ""
	}
	owner, err := h.Actor.Username()
	if err != nil {
		return ""
	}
	return owner
}

func (h *Handler) tailnovaDrivePrefs(prefs ipn.PrefsView) ipn.PrefsView {
	if h.PermitWrite || !prefs.Valid() || prefs.DriveShares().Len() == 0 {
		return prefs
	}
	owner := h.tailnovaDriveOwner()
	p := prefs.AsStruct()
	p.DriveShares = slices.DeleteFunc(p.DriveShares, func(s *drive.Share) bool { return owner == "" || s == nil || s.As != owner })
	return p.View()
}

func (h *Handler) tailnovaDriveNotify(n *ipn.Notify) *ipn.Notify {
	if h.PermitWrite || (n.Prefs == nil && n.DriveShares.IsNil()) {
		return n
	}
	// Notifications are shared across watchers; never redact the original.
	copied := *n
	if n.Prefs != nil {
		prefs := h.tailnovaDrivePrefs(*n.Prefs)
		copied.Prefs = &prefs
	}
	if !n.DriveShares.IsNil() {
		owner := h.tailnovaDriveOwner()
		rows := make([]*drive.Share, 0)
		for _, row := range n.DriveShares.All() {
			if row.Valid() && owner != "" && row.As() == owner {
				rows = append(rows, row.AsStruct())
			}
		}
		// Preserve a non-nil empty slice: it is a share-change event, unlike nil.
		copied.DriveShares = views.SliceOfViews(rows)
	}
	return &copied
}

// The private protocol endpoint never falls back to unbound upstream behavior.
// Older daemons lack this route and therefore cannot accidentally mutate shares.
func (h *Handler) serveTailNovaShares(w http.ResponseWriter, r *http.Request) {
	if r.Header.Get("X-TailNova-Account") == "" || r.Header.Get("X-TailNova-Session") == "" {
		http.Error(w, "TailNova share account required", http.StatusBadRequest)
		return
	}
	h.serveShares(w, r)
}

func (h *Handler) tailnovaDriveGuard(w http.ResponseWriter, r *http.Request) (g ipnlocal.TailNovaDriveGuard, ok bool) {
	deny := func() (ipnlocal.TailNovaDriveGuard, bool) {
		http.Error(w, "TailNova share access denied", http.StatusForbidden)
		return g, false
	}
	bad := func() (ipnlocal.TailNovaDriveGuard, bool) {
		http.Error(w, "invalid TailNova share precondition", http.StatusBadRequest)
		return g, false
	}
	if !h.PermitRead {
		return deny()
	}
	if !h.PermitWrite {
		g.Owner = h.tailnovaDriveOwner()
		if g.Owner == "" {
			return deny()
		}
		g.Restricted = true
	}
	g.Account = r.Header.Get("X-TailNova-Account")
	g.Session = r.Header.Get("X-TailNova-Session")
	if (g.Account == "") != (g.Session == "") {
		return bad()
	}
	precondition := r.Header.Get("X-TailNova-Share-Expected")
	if len(r.Header.Values("X-TailNova-Account")) > 1 || len(r.Header.Values("X-TailNova-Session")) > 1 || len(r.Header.Values("X-TailNova-Share-Expected")) > 1 {
		return bad()
	}
	if g.Account == "" || r.Method == http.MethodGet {
		if precondition != "" {
			return bad()
		}
		return g, true
	}
	switch r.Method {
	case http.MethodPut:
		if precondition != "absent" {
			return bad()
		}
		g.Create = true
	case http.MethodPost, http.MethodDelete:
		if precondition == "" || len(precondition) > 512<<10 {
			return bad()
		}
		b, err := hex.DecodeString(precondition)
		if err != nil {
			return bad()
		}
		var row []string
		if json.Unmarshal(b, &row) != nil || len(row) != 3 || row[0] == "" || row[1] == "" {
			return bad()
		}
		g.Expected = &drive.Share{Name: row[0], Path: row[1], As: row[2]}
	default:
		return bad()
	}
	return g, true
}

func tailnovaDriveError(w http.ResponseWriter, err error) bool {
	switch {
	case errors.Is(err, ipnlocal.ErrTailNovaDrivePermission):
		http.Error(w, "TailNova share access denied", http.StatusForbidden)
	case errors.Is(err, ipnlocal.ErrTailNovaDriveAccount), errors.Is(err, ipnlocal.ErrTailNovaDriveChanged):
		http.Error(w, "TailNova share changed; refresh", http.StatusConflict)
	default:
		return false
	}
	return true
}
