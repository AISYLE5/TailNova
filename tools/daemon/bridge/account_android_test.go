// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"io"
	"net/http"
	"strings"
	"testing"

	"tailscale.com/client/local"
	"tailscale.com/ipn"
)

type fixtureTransport func(*http.Request) (*http.Response, error)

func (f fixtureTransport) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }

func TestAccount(t *testing.T) {
	const address = "https://login.tailscale.com/a/abc"
	for _, bad := range []string{"http://login.tailscale.com/a/abc", "https://login.tailscale.com.invalid/a/abc", "https://user@login.tailscale.com/a/abc"} {
		if loginURL(bad, map[string]any{}) == nil {
			t.Fatal(bad)
		}
	}
	var calls []string
	lc := local.Client{OmitAuth: true, Transport: fixtureTransport(func(r *http.Request) (*http.Response, error) {
		route := strings.TrimPrefix(r.URL.Path, "/localapi/v0/")
		calls = append(calls, route)
		status, body := 200, "{}"
		switch route {
		case "status":
			body = `{"BackendState":"NeedsLogin"}`
		case "profiles/":
			status = 201
		case "watch-ipn-bus":
			body = `{"BrowseToURL":"https://login.tailscale.com/a/abc"}`
		case "start", "login-interactive":
			status = 204
		case "prefs":
			var edit ipn.MaskedPrefs
			if json.NewDecoder(r.Body).Decode(&edit) != nil || !edit.ShieldsUpSet || !edit.ShieldsUp || edit.RouteAllSet {
				t.Fatal("unexpected edit")
			}
		default:
			t.Fatal(route)
		}
		return &http.Response{StatusCode: status, Body: io.NopCloser(strings.NewReader(body))}, nil
	})}
	reply := map[string]any{}
	if e := login(context.Background(), &lc, reply); e != nil || reply["url"] != address {
		t.Fatal(e, reply)
	}
	if strings.Join(calls, ",") != "status,profiles/,watch-ipn-bus,start,login-interactive" {
		t.Fatal(calls)
	}
	if setPreference(context.Background(), &lc, "shields-up=true") != nil {
		t.Fatal("edit")
	}
	for _, bad := range []string{"run-ssh=1", "unknown=true", "shields-up=true\nlogout"} {
		if setPreference(context.Background(), &lc, bad) == nil {
			t.Fatal(bad)
		}
	}
}
