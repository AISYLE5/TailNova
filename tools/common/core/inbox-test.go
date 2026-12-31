// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"tailscale.com/ipn/ipnlocal"
	"tailscale.com/ipn/localapi"
	"tailscale.com/ipn/store/mem"
	"tailscale.com/tsd"
	"tailscale.com/types/logger"
	"tailscale.com/types/logid"
	"tailscale.com/util/eventbus/eventbustest"
	"tailscale.com/wgengine"
)

func TestTailNovaInboxRoutes(t *testing.T) {
	// Exercise LocalAPI dispatch, including its distinct exact and prefix routes.
	sys := tsd.NewSystemWithBus(eventbustest.NewBus(t))
	sys.Set(new(mem.Store))
	eng, err := wgengine.NewFakeUserspaceEngine(logger.Discard, sys.Set, sys.HealthTracker.Get(), sys.UserMetricsRegistry(), sys.Bus.Get())
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(eng.Close)
	sys.Set(eng)
	lb, err := ipnlocal.NewLocalBackend(logger.Discard, logid.PublicID{}, sys, 0)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(lb.Shutdown)
	h := localapi.NewHandler(localapi.HandlerConfig{Backend: lb, Logf: logger.Discard})
	const list = "http://local-tailscaled.sock/localapi/v0/tailnova-inbox"
	item := list + "/" + strings.Repeat("a", 64)
	for _, tc := range []struct{ method, url string }{{"GET", list}, {"GET", item}, {"DELETE", item}} {
		w := httptest.NewRecorder()
		h.ServeHTTP(w, httptest.NewRequest(tc.method, tc.url, nil))
		// Without write permission all three requests must hit the inbox guard.
		if w.Code != http.StatusForbidden || strings.TrimSpace(w.Body.String()) != "file access denied" {
			t.Errorf("%s %s: %d %s", tc.method, tc.url, w.Code, w.Body.String())
		}
	}
}

func inboxManager(t *testing.T) (string, func() *manager) {
	t.Helper()
	dir := t.TempDir()
	ops, err := newFileOps(dir)
	if err != nil {
		t.Fatal(err)
	}
	return dir, func() *manager {
		m := managerOptions{fileOps: ops, TailNovaScope: "profile:node"}.New()
		t.Cleanup(m.Shutdown)
		return m
	}
}

func TestTailNovaInboxGeneration(t *testing.T) {
	dir, makeManager := inboxManager(t)
	m := makeManager()
	path := filepath.Join(dir, "same.txt")
	if err := os.WriteFile(path, []byte("one"), 0600); err != nil {
		t.Fatal(err)
	}
	page, err := m.tailnovaPage("", 0, 1024)
	rows := page.Items
	if err != nil || len(rows) != 1 {
		t.Fatal(rows, err)
	}
	old := rows[0]
	m2 := makeManager()
	page, err = m2.tailnovaPage("", 0, 1024)
	rows = page.Items
	if err != nil || len(rows) != 1 || old.ID != rows[0].ID {
		t.Fatal("generation not stable", rows, err)
	}
	if err = m.tailnovaDelete(context.Background(), old.ID); err != nil {
		t.Fatal(err)
	}
	if _, err = m2.PutFile("peer", "same.txt", strings.NewReader("two"), 0, 3); err != nil {
		t.Fatal(err)
	}
	page, err = m2.tailnovaPage("", 0, 1024)
	rows = page.Items
	if err != nil || len(rows) != 1 || old.ID == rows[0].ID {
		t.Fatal("replacement reused generation", rows, err)
	}
	if err = m2.tailnovaDelete(context.Background(), old.ID); !errors.Is(err, errTailNovaItemChanged) {
		t.Fatal("old ack:", err)
	}
	if b, err := os.ReadFile(path); err != nil || string(b) != "two" {
		t.Fatal("new file removed", err)
	}
}

func TestTailNovaInboxPartialRestart(t *testing.T) {
	dir, makeManager := inboxManager(t)
	m := makeManager()
	id := clientID("peer")
	name := "same.txt"
	partial := filepath.Join(dir, m.tailnovaPartialName(id, name))
	if err := os.WriteFile(partial, []byte("obsolete long partial"), 0600); err != nil {
		t.Fatal(err)
	}
	n, err := m.PutFile(id, name, strings.NewReader("two"), 0, 3)
	if err != nil || n != 3 {
		t.Fatal(n, err)
	}
	if b, err := os.ReadFile(filepath.Join(dir, name)); err != nil || string(b) != "two" {
		t.Fatal("stale trailing bytes", err, string(b))
	}
}

func TestTailNovaInboxPageSize(t *testing.T) {
	var page tailnovaInboxPage
	for i := 0; i < 1024; i++ {
		name := strings.Repeat("&", 251) + fmt.Sprintf("%04d", i)
		page.Items = append(page.Items, tailnovaItem{Name: name, ID: fmt.Sprintf("%064x", i)})
	}
	var body bytes.Buffer
	if err := page.writeJSON(&body); err != nil || body.Len() > 1<<20 {
		t.Fatalf("inbox page: %d bytes, %v", body.Len(), err)
	}
}

func TestTailNovaInboxHiddenArchiveCollision(t *testing.T) {
	dir, makeManager := inboxManager(t)
	m := makeManager()
	for _, name := range []string{".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst"} {
		for _, body := range []string{"first", "second"} {
			if _, err := m.PutFile("peer", name, strings.NewReader(body), 0, int64(len(body))); err != nil {
				t.Fatalf("%s: %v", name, err)
			}
		}
		for file, want := range map[string]string{name: "first", name + " (1)": "second"} {
			if got, err := os.ReadFile(filepath.Join(dir, file)); err != nil || string(got) != want {
				t.Fatalf("%s: got %q, %v", file, got, err)
			}
		}
	}
}

func TestTailNovaInboxLongNameAndPages(t *testing.T) {
	_, makeManager := inboxManager(t)
	m := makeManager()
	name := strings.Repeat("中", 85)
	for i := 0; i < 3; i++ {
		if _, err := m.PutFile("peer", name, strings.NewReader("hi"), 0, 2); err != nil {
			t.Fatal(err)
		}
	}
	p, err := m.tailnovaPage("", 0, 1)
	if err != nil || len(p.Items) != 1 || p.Next == "" {
		t.Fatal(p, err)
	}
	q, err := m.tailnovaPage(p.Next, p.Revision, 2)
	if err != nil || len(q.Items) != 2 || q.Next != "" {
		t.Fatal(q, err)
	}
	if err := m.tailnovaDelete(context.Background(), p.Items[0].ID); err != nil {
		t.Fatal(err)
	}
	if err := m.tailnovaDelete(context.Background(), p.Items[0].ID); !errors.Is(err, errTailNovaItemChanged) {
		t.Fatal(err)
	}
	if _, err := m.tailnovaPage(p.Next, p.Revision, 1); !errors.Is(err, errTailNovaInboxChanged) {
		t.Fatal(err)
	}
	for _, bad := range []string{"foo?.txt", "CON.txt", " bad", "name.", "x.Partial", "x.deleted"} {
		if _, err := m.PutFile("peer", bad, strings.NewReader("x"), 0, 1); !errors.Is(err, ErrInvalidFileName) {
			t.Fatal(bad, err)
		}
	}
}

func TestTailNovaContextReaderCancelled(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	r := tailnovaContextReader{ctx, strings.NewReader("secret")}
	if n, err := r.Read(make([]byte, 8)); n != 0 || !errors.Is(err, context.Canceled) {
		t.Fatal(n, err)
	}
}
