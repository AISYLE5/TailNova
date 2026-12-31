// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/url"

	"tailscale.com/client/local"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnauth"
)

// The daemon owns browser login even after the requesting UI disconnects.
// Never persist the sign-in URL or stream backend diagnostics to the app.
func (s *service) account(ctx context.Context, w io.Writer, args []string) bool {
	if !s.accountLock.TryLock() {
		io.WriteString(w, "{\"ok\":false,\"error\":\"account busy\"}\n")
		return false
	}
	defer s.accountLock.Unlock()
	lc := &s.client
	command := args[0]
	reply := map[string]any{"ok": true}
	var err error
	switch command {
	case "login":
		err = login(ctx, lc, reply)
	case "logout":
		if len(args) != 3 {
			err = fmt.Errorf("invalid account")
		} else {
			err = s.lb.Logout(ctx, ipnauth.Self, args[1], args[2])
		}
	case "set":
		if len(args) != 5 {
			err = fmt.Errorf("invalid preference")
		} else {
			err = s.lb.TailNovaEditPreference(ipnauth.Self, args[3], args[4], args[1], args[2])
		}
	default:
		err = fmt.Errorf("invalid account command")
	}
	if err != nil {
		reason := err.Error()
		switch reason {
		case "invalid preference", "set: invalid routes", "set: invalid exit node", "set: exit node conflict", "TailNova account or session changed":
		default:
			reason = "account operation failed"
		}
		reply = map[string]any{"ok": false, "error": reason}
	}
	if err == nil && command != "login" {
		return true
	}
	json.NewEncoder(w).Encode(reply)
	return false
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
