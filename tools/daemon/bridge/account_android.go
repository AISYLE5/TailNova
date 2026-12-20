// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/url"
	"strings"

	"tailscale.com/client/local"
	"tailscale.com/ipn"
)

// The daemon owns browser login even after the requesting UI disconnects.
// Never persist the sign-in URL or stream backend diagnostics to the app.
func (s *service) account(ctx context.Context, w io.Writer, command string) {
	if !s.accountLock.TryLock() {
		io.WriteString(w, "{\"ok\":false,\"error\":\"account busy\"}\n")
		return
	}
	defer s.accountLock.Unlock()
	lc := local.Client{Socket: home + "/tailscaled.sock", UseSocketOnly: true}
	reply := map[string]any{"ok": true}
	var err error
	switch command {
	case "login":
		err = login(ctx, &lc, reply)
	case "logout":
		err = lc.Logout(ctx)
	default:
		err = setPreference(ctx, &lc, command)
	}
	if err != nil {
		reply = map[string]any{"ok": false, "error": "account operation failed"}
	}
	if err == nil && command != "login" {
		io.WriteString(w, "ok\n")
		return
	}
	json.NewEncoder(w).Encode(reply)
}

func setPreference(ctx context.Context, lc *local.Client, command string) error {
	key, value, _ := strings.Cut(command, "=")
	if value != "true" && value != "false" {
		return fmt.Errorf("invalid boolean")
	}
	on := value == "true"
	var edit ipn.MaskedPrefs
	switch key {
	case "accept-routes":
		edit.RouteAll, edit.RouteAllSet = on, true
	case "shields-up":
		edit.ShieldsUp, edit.ShieldsUpSet = on, true
	case "run-ssh":
		edit.RunSSH, edit.RunSSHSet = on, true
	case "run-webclient":
		edit.RunWebClient, edit.RunWebClientSet = on, true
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
