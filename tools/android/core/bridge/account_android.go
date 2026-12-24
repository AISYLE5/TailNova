// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/netip"
	"net/url"
	"strings"

	"tailscale.com/client/local"
	"tailscale.com/ipn"
	"tailscale.com/net/netutil"
	"tailscale.com/tailcfg"
)

// The daemon owns browser login even after the requesting UI disconnects.
// Never persist the sign-in URL or stream backend diagnostics to the app.
func (s *service) account(ctx context.Context, w io.Writer, command string) bool {
	if !s.accountLock.TryLock() {
		io.WriteString(w, "{\"ok\":false,\"error\":\"account busy\"}\n")
		return false
	}
	defer s.accountLock.Unlock()
	lc := &s.client
	reply := map[string]any{"ok": true}
	var err error
	switch command {
	case "login":
		err = login(ctx, lc, reply)
	case "logout":
		err = lc.Logout(ctx)
	default:
		err = setPreference(ctx, lc, command)
	}
	if err != nil {
		reason := "account operation failed"
		// Only return known, safe preference errors; other LocalAPI diagnostics
		// can contain private account and device information.
		if errors.Is(err, errInvalidRoutes) || errors.Is(err, errInvalidExitNode) || errors.Is(err, errExitNodeConflict) {
			reason = err.Error()
		}
		reply = map[string]any{"ok": false, "error": reason}
	}
	if err == nil && command != "login" {
		return true
	}
	json.NewEncoder(w).Encode(reply)
	return false
}

var (
	errInvalidRoutes    = errors.New("set: invalid routes")
	errInvalidExitNode  = errors.New("set: invalid exit node")
	errExitNodeConflict = errors.New("set: exit node conflict")
)

// The two default routes are owned exclusively by the exit-node setting.
// Replacing the subnet list must not implicitly enable or disable it.
func subnetRoutes(value string, advertiseExit bool) ([]netip.Prefix, error) {
	if value = strings.TrimSpace(value); value != "" {
		parts := strings.Split(value, ",")
		for i := range parts {
			parts[i] = strings.TrimSpace(parts[i])
		}
		value = strings.Join(parts, ",")
	}
	routes, err := netutil.CalcAdvertiseRoutes(value, false)
	if err != nil {
		return nil, errInvalidRoutes
	}
	for _, route := range routes {
		if route.Bits() == 0 {
			return nil, errInvalidRoutes
		}
	}
	prefs := ipn.Prefs{AdvertiseRoutes: routes}
	prefs.SetAdvertiseExitNode(advertiseExit)
	return prefs.AdvertiseRoutes, nil
}

func setPreference(ctx context.Context, lc *local.Client, command string) error {
	key, value, ok := strings.Cut(command, "=")
	if !ok {
		return fmt.Errorf("invalid preference")
	}
	if key != "exit-node" && key != "advertise-routes" && value != "true" && value != "false" {
		return fmt.Errorf("invalid boolean")
	}
	on := value == "true"
	var edit ipn.MaskedPrefs
	switch key {
	case "accept-routes":
		edit.RouteAll, edit.RouteAllSet = on, true
	case "accept-dns":
		edit.CorpDNS, edit.CorpDNSSet = on, true
	case "exit-node-allow-lan-access":
		edit.ExitNodeAllowLANAccess, edit.ExitNodeAllowLANAccessSet = on, true
	case "shields-up":
		edit.ShieldsUp, edit.ShieldsUpSet = on, true
	case "run-ssh":
		edit.RunSSH, edit.RunSSHSet = on, true
	case "run-webclient":
		edit.RunWebClient, edit.RunWebClientSet = on, true
	case "exit-node":
		// A stable node ID disambiguates duplicate names and survives IP changes.
		// Reset IP and automatic selection when picking a specific node or none.
		if value != "" {
			st, err := lc.Status(ctx)
			if err != nil {
				return err
			}
			found := false
			for _, peer := range st.Peer {
				if peer != nil && peer.ID == tailcfg.StableNodeID(value) && peer.ExitNodeOption {
					found = true
					break
				}
			}
			if !found {
				return errInvalidExitNode
			}
			current, err := lc.GetPrefs(ctx)
			if err != nil {
				return err
			}
			if current.AdvertisesExitNode() {
				return errExitNodeConflict
			}
		}
		edit.ExitNodeID, edit.ExitNodeIDSet = tailcfg.StableNodeID(value), true
		edit.ExitNodeIPSet, edit.AutoExitNodeSet = true, true
	case "advertise-routes", "advertise-exit-node":
		current, err := lc.GetPrefs(ctx)
		if err != nil {
			return err
		}
		if key == "advertise-routes" {
			edit.AdvertiseRoutes, err = subnetRoutes(value, current.AdvertisesExitNode())
			if err != nil {
				return err
			}
		} else {
			if on && (current.ExitNodeID != "" || current.ExitNodeIP.IsValid() || current.AutoExitNode != "") {
				return errExitNodeConflict
			}
			current.SetAdvertiseExitNode(on)
			edit.AdvertiseRoutes = current.AdvertiseRoutes
		}
		edit.AdvertiseRoutesSet = true
	default:
		return fmt.Errorf("unknown preference")
	}
	_, err := lc.EditPrefs(ctx, &edit)
	return err
}

func login(ctx context.Context, lc *local.Client, reply map[string]any) error {
	st, err := lc.StatusWithoutPeers(ctx)
	if err != nil {
		return err
	}
	switch st.BackendState {
	case "Running", "NeedsMachineAuth", "Starting":
		reply["alreadyLoggedIn"] = true
		reply["backend"] = st.BackendState
		return nil
	}
	// Resume an existing flow without replacing its profile.
	if st.AuthURL != "" {
		return loginURL(st.AuthURL, reply)
	}
	if err := lc.SwitchToEmptyProfile(ctx); err != nil {
		return err
	}
	watch, err := lc.WatchIPNBus(ctx, ipn.NotifyNoPrivateKeys)
	if err != nil {
		return err
	}
	defer watch.Close()
	prefs := ipn.NewPrefs()
	prefs.WantRunning = true
	prefs.ControlURL = ipn.DefaultControlURL
	if err := lc.Start(ctx, ipn.Options{UpdatePrefs: prefs}); err != nil {
		return err
	}
	if err := lc.StartLoginInteractive(ctx); err != nil {
		return err
	}
	for {
		n, err := watch.Next()
		if err != nil {
			return err
		}
		if n.ErrMessage != nil {
			return fmt.Errorf("sign in failed")
		}
		if n.BrowseToURL != nil && *n.BrowseToURL != "" {
			return loginURL(*n.BrowseToURL, reply)
		}
		if n.State != nil && (*n.State == ipn.Running || *n.State == ipn.NeedsMachineAuth) {
			reply["alreadyLoggedIn"] = true
			return nil
		}
	}
}

func loginURL(raw string, reply map[string]any) error {
	u, err := url.Parse(raw)
	if err != nil || u.Scheme != "https" || u.Host != "login.tailscale.com" || u.User != nil || u.Path == "" {
		return fmt.Errorf("invalid sign-in URL")
	}
	reply["url"] = raw
	reply["alreadyLoggedIn"] = false
	return nil
}
