// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"tailscale.com/drive"
	"tailscale.com/ipn"
	"tailscale.com/types/views"
)

// Standalone native supervisor test: no real daemon or service is contacted.
var subCommands = map[string]*func([]string) error{}

func TestTailNovaDriveServer(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	root := t.TempDir()
	if err := os.WriteFile(filepath.Join(root, "test.txt"), []byte("fixture"), 0600); err != nil {
		t.Fatal(err)
	}
	second := t.TempDir()
	if err := os.WriteFile(filepath.Join(second, "other.txt"), []byte("other"), 0600); err != nil {
		t.Fatal(err)
	}
	state := ipn.Running
	initial := ipn.Notify{State: &state, SessionID: "fixture", DriveShares: views.SliceOfViews([]*drive.Share{{Name: "a", Path: root}})}
	events := make(chan ipn.Notify, 8)
	registered := make(chan string, 2)
	checked := make(chan struct{}, 8)
	done := make(chan error, 1)
	next := func() (ipn.Notify, error) {
		select {
		case n, ok := <-events:
			if !ok {
				return ipn.Notify{}, io.EOF
			}
			return n, nil
		case <-ctx.Done():
			return ipn.Notify{}, ctx.Err()
		}
	}
	verify := func(context.Context, map[string]string) (string, bool) {
		checked <- struct{}{}
		return "fixture-account", true
	}
	register := func(_ context.Context, addr, session, identity string) error {
		if session != "fixture" || identity != "fixture-account" {
			return io.ErrUnexpectedEOF
		}
		registered <- addr
		return nil
	}
	go func() { done <- tailnovaDriveWatch(ctx, next, verify, register, cancel) }()
	events <- initial
	var addr string
	select {
	case addr = <-registered:
	case <-time.After(5 * time.Second):
		t.Fatal("server not registered")
	}
	token, endpoint, ok := strings.Cut(addr, "|")
	host, _, err := net.SplitHostPort(endpoint)
	if !ok || err != nil || host != "127.0.0.1" || len(token) != 64 {
		t.Fatal("invalid server address")
	}
	httpClient := &http.Client{Timeout: time.Second}
	request := func(method, path string) (int, string, error) {
		r, e := http.NewRequest(method, "http://"+endpoint+path, nil)
		if e != nil {
			return 0, "", e
		}
		if method == "PROPFIND" {
			r.Header.Set("Depth", "1")
		}
		resp, e := httpClient.Do(r)
		if e != nil {
			return 0, "", e
		}
		defer resp.Body.Close()
		data, e := io.ReadAll(resp.Body)
		return resp.StatusCode, string(data), e
	}
	check := func(method, path string, want int, text string) {
		t.Helper()
		status, data, e := request(method, path)
		if e != nil || status != want || !strings.Contains(data, text) {
			t.Fatalf("request failed: %s status=%d", method, status)
		}
	}
	check("PROPFIND", "/bogus/a/", 403, "")
	check("PROPFIND", "/"+token+"/a/", 207, "test.txt")
	check("GET", "/"+token+"/a/test.txt", 200, "fixture")
	// Duplicate and changed snapshots must not create a new listener/token.
	events <- ipn.Notify{DriveShares: initial.DriveShares}
	events <- ipn.Notify{DriveShares: views.SliceOfViews([]*drive.Share{{Name: "b", Path: second}})}
	deadline := time.Now().Add(5 * time.Second)
	for {
		status, data, e := request("GET", "/"+token+"/b/other.txt")
		if e == nil && status == 200 && data == "other" {
			break
		}
		if time.Now().After(deadline) {
			t.Fatal("share not updated")
		}
		time.Sleep(10 * time.Millisecond)
	}
	check("GET", "/"+token+"/a/test.txt", 404, "")
	select {
	case <-registered:
		t.Fatal("file server was restarted")
	default:
	}
	events <- ipn.Notify{DriveShares: views.SliceOfViews([]*drive.Share{})}
	select {
	case e := <-done:
		if e != nil {
			t.Fatal(e)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("empty share server did not stop")
	}
	httpClient.CloseIdleConnections()
	if _, _, e := request("GET", "/"+token+"/b/other.txt"); e == nil {
		t.Fatal("listener still accepts requests")
	}
}

func TestTailNovaDriveWatchStops(t *testing.T) {
	for _, what := range []string{"disconnect", "state", "permission", "account", "session"} {
		t.Run(what, func(t *testing.T) {
			ctx, cancel := context.WithCancel(context.Background())
			defer cancel()
			root := t.TempDir()
			state := ipn.Running
			list := views.SliceOfViews([]*drive.Share{{Name: "a", Path: root}})
			initial := ipn.Notify{State: &state, SessionID: "fixture", DriveShares: list}
			nextCount, verifies := 0, 0
			next := func() (ipn.Notify, error) {
				nextCount++
				if nextCount == 1 {
					return initial, nil
				}
				if nextCount > 2 {
					t.Fatal("continued after invalid state")
				}
				switch what {
				case "disconnect":
					return ipn.Notify{}, io.EOF
				case "state":
					s := ipn.Stopped
					return ipn.Notify{State: &s}, nil
				case "session":
					return ipn.Notify{SessionID: "other"}, nil
				default:
					return ipn.Notify{DriveShares: list}, nil
				}
			}
			verify := func(context.Context, map[string]string) (string, bool) {
				verifies++
				if verifies > 2 && what == "permission" {
					return "", false
				}
				if verifies > 2 && what == "account" {
					return "other", true
				}
				return "fixture", true
			}
			registrations := 0
			if err := tailnovaDriveWatch(ctx, next, verify, func(context.Context, string, string, string) error { registrations++; return nil }, cancel); err != nil {
				t.Fatal(err)
			}
			if registrations != 1 {
				t.Fatalf("registered %d times", registrations)
			}
		})
	}
}

func TestTailNovaDriveRejectsUnsafeShares(t *testing.T) {
	for _, s := range []*drive.Share{
		{Name: "a", Path: "relative"},
		{Name: "a", Path: "\\\\server\\share"},
		{Name: "a", Path: "C:\\folder", As: "other"},
		{Name: "../bad", Path: "C:\\folder"},
	} {
		if _, ok := tailnovaDriveShares(ipn.Notify{DriveShares: views.SliceOfViews([]*drive.Share{s})}); ok {
			t.Fatal("unsafe share accepted")
		}
	}
}

func TestTailNovaDriveRegistrationHeaders(t *testing.T) {
	calls := 0
	do := func(r *http.Request) (*http.Response, error) {
		calls++
		body, err := io.ReadAll(r.Body)
		if err != nil || r.Method != http.MethodPut || r.URL.Path != "/localapi/v0/drive/fileserver-address" ||
			string(body) != "fixture-address" || r.Header.Get("X-TailNova-Drive-Session") != "fixture-session" ||
			r.Header.Get("X-TailNova-Drive-Identity") != "fixture-identity" {
			t.Fatal("invalid registration request")
		}
		return &http.Response{StatusCode: http.StatusForbidden, Body: io.NopCloser(strings.NewReader(""))}, nil
	}
	if tailnovaRegisterDrive(t.Context(), do, "fixture-address", "fixture-session", "fixture-identity") == nil || calls != 1 {
		t.Fatal("denial was ignored or retried without identity")
	}
	if tailnovaRegisterDrive(t.Context(), do, "fixture-address", "", "fixture-identity") == nil || calls != 1 {
		t.Fatal("missing identity did not fail closed")
	}
}
