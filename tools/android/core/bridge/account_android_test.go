// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/netip"
	"reflect"
	"strings"
	"testing"

	"tailscale.com/client/local"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/types/key"
)

type fixtureTransport func(*http.Request) (*http.Response, error)

func (f fixtureTransport) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }

func TestAccount(t *testing.T) {
	const address = "https://login.tailscale.com/a/abc"
	for _, bad := range []string{"http://login.tailscale.com/a/abc", "https://login.tailscale.com.invalid/a/abc", "https://user@login.tailscale.com/a/abc"} {
		if err := loginURL(bad, map[string]any{}); err == nil {
			t.Fatalf("accepted sign-in URL %q", bad)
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
	if err := login(context.Background(), &lc, reply); err != nil || reply["url"] != address {
		t.Fatalf("login: err=%v, reply=%v", err, reply)
	}
	if strings.Join(calls, ",") != "status,profiles/,watch-ipn-bus,start,login-interactive" {
		t.Fatalf("LocalAPI calls = %v", calls)
	}
	if err := setPreference(context.Background(), &lc, "shields-up=true"); err != nil {
		t.Fatalf("save preference: %v", err)
	}
	for _, bad := range []string{"run-ssh=1", "unknown=true", "shields-up=true\nlogout"} {
		if err := setPreference(context.Background(), &lc, bad); err == nil {
			t.Fatalf("accepted preference %q", bad)
		}
	}
}

func TestNetworkPreferences(t *testing.T) {
	ctx := context.Background()
	subnet := netip.MustParsePrefix("192.168.1.0/24")
	ipv6 := netip.MustParsePrefix("fd12:3456::/64")
	current := ipn.Prefs{AdvertiseRoutes: []netip.Prefix{subnet}}
	st := ipnstate.Status{Peer: map[key.NodePublic]*ipnstate.PeerStatus{
		key.NewNode().Public(): {ID: "exit-a", HostName: "same-name", ExitNodeOption: true,
			Online: true, TailscaleIPs: []netip.Addr{netip.MustParseAddr("100.64.0.1")}},
		key.NewNode().Public(): {ID: "normal-b", HostName: "same-name", ExitNodeOption: false},
	}}
	edits := 0
	var edit ipn.MaskedPrefs
	lc := local.Client{OmitAuth: true, Transport: fixtureTransport(func(r *http.Request) (*http.Response, error) {
		var body []byte
		switch r.URL.Path {
		case "/localapi/v0/status":
			body, _ = json.Marshal(st)
		case "/localapi/v0/prefs":
			if r.Method == http.MethodPatch {
				edit = ipn.MaskedPrefs{}
				if err := json.NewDecoder(r.Body).Decode(&edit); err != nil {
					t.Fatal(err)
				}
				edits++
				current.ApplyEdits(&edit)
			}
			body, _ = json.Marshal(current)
		default:
			t.Fatalf("unexpected LocalAPI call: %s", r.URL.Path)
		}
		return &http.Response{StatusCode: 200, Body: io.NopCloser(strings.NewReader(string(body)))}, nil
	})}
	save := func(command string) {
		t.Helper()
		if err := setPreference(ctx, &lc, command); err != nil {
			t.Fatalf("%s: %v", command, err)
		}
	}
	reject := func(command string, want error) {
		t.Helper()
		before := edits
		if err := setPreference(ctx, &lc, command); !errors.Is(err, want) || edits != before {
			t.Fatalf("%s: err=%v; edits=%d vs %d", command, err, edits, before)
		}
	}
	save("accept-dns=true")
	if !edit.CorpDNSSet || !current.CorpDNS || edit.RouteAllSet {
		t.Fatal("unexpected DNS edit")
	}
	save("exit-node-allow-lan-access=true")
	if !edit.ExitNodeAllowLANAccessSet || !current.ExitNodeAllowLANAccess || edit.ExitNodeIDSet {
		t.Fatal("unexpected LAN edit")
	}
	reject("exit-node=normal-b", errInvalidExitNode)
	save("exit-node=exit-a")
	if !edit.ExitNodeIDSet || !edit.ExitNodeIPSet || !edit.AutoExitNodeSet || current.ExitNodeID != "exit-a" {
		t.Fatal("exit node selection did not use stable ID")
	}
	reject("advertise-exit-node=true", errExitNodeConflict)
	save("exit-node=")
	if current.ExitNodeID != "" || current.ExitNodeIP.IsValid() || current.AutoExitNode != "" {
		t.Fatal("exit node not cleared")
	}
	save("advertise-exit-node=true")
	if !current.AdvertisesExitNode() || len(current.AdvertiseRoutes) != 3 || current.AdvertiseRoutes[0] != subnet {
		t.Fatal("exit node switch lost subnet routes")
	}
	reject("exit-node=exit-a", errExitNodeConflict)
	reject("advertise-routes=0.0.0.0/0,::/0", errInvalidRoutes)
	reject("advertise-routes=192.168.1.1/24", errInvalidRoutes)
	save("advertise-routes=192.168.1.0/24, fd12:3456::/64")
	if !current.AdvertisesExitNode() || len(current.AdvertiseRoutes) != 4 {
		t.Fatal("subnet change lost exit advertisement")
	}
	_, exitNodes, families := dashboardPeers(&st)
	if families != family4 {
		t.Fatal("incorrect online families")
	}
	doc := networkDocument(current.View(), exitNodes)
	if got := doc["advertiseRoutes"]; !reflect.DeepEqual(got, []string{subnet.String(), ipv6.String()}) {
		t.Fatalf("network document routes: %v", got)
	}
	nodes := doc["exitNodes"].([]document)
	if len(nodes) != 1 || nodes[0]["host"] != "same-name" || nodes[0]["online"] != true {
		t.Fatalf("wrong exit nodes: %v", nodes)
	}
	save("advertise-exit-node=false")
	if current.AdvertisesExitNode() || !reflect.DeepEqual(current.AdvertiseRoutes, []netip.Prefix{subnet, ipv6}) {
		t.Fatalf("exit disable did not preserve subnets: %v", current.AdvertiseRoutes)
	}
	save("advertise-exit-node=true")
	save("advertise-routes=")
	if !current.AdvertisesExitNode() || len(current.AdvertiseRoutes) != 2 {
		t.Fatal("clearing subnets lost default routes")
	}
}
