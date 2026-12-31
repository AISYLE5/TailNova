// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"archive/zip"
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"
)

type fake struct {
	live, fail    bool
	starts, stops int
}

func (s *fake) active() (bool, error) { return s.live, nil }
func (s *fake) stop() error           { s.stops++; s.live = false; return nil }
func (s *fake) start() error          { s.starts++; s.live = true; return nil }
func (s *fake) healthy() error {
	if s.fail {
		s.fail = false
		return errors.New("private socket not ready")
	}
	return nil
}
func write(t *testing.T, p string, b []byte) {
	t.Helper()
	if e := os.WriteFile(p, b, 0644); e != nil {
		t.Fatal(e)
	}
}
func fixture(t *testing.T) (string, string) {
	r := t.TempDir()
	for _, n := range []string{"core", "next"} {
		if e := os.Mkdir(filepath.Join(r, n), 0755); e != nil {
			t.Fatal(e)
		}
		write(t, filepath.Join(r, n, "identity"), []byte(n))
	}
	return r, filepath.Join(r, "next")
}
func TestCoreTransaction(t *testing.T) {
	for _, c := range []struct {
		name                    string
		live, fail, interrupted bool
		want                    string
		starts, stops           int
	}{
		{"running", true, false, false, "next", 1, 1},
		{"stopped", false, false, false, "next", 0, 0},
		{"rollback", true, true, false, "core", 2, 2},
		{"interrupted", true, false, true, "core", 1, 0},
	} {
		t.Run(c.name, func(t *testing.T) {
			r, n := fixture(t)
			svc := &fake{live: c.live, fail: c.fail}
			var err error
			if c.interrupted {
				svc.live = false
				write(t, filepath.Join(r, ".core-was-running"), []byte("true"))
				if err = os.Rename(filepath.Join(r, "core"), filepath.Join(r, ".core-previous")); err != nil {
					t.Fatal(err)
				}
				err = recoverCore(r, svc)
			} else {
				err = swap(r, n, svc)
			}
			if (err != nil) != c.fail {
				t.Fatal(err)
			}
			b, err := os.ReadFile(filepath.Join(r, "core", "identity"))
			if err != nil || string(b) != c.want || svc.live != c.live || svc.starts != c.starts || svc.stops != c.stops {
				t.Fatal(string(b), err, svc)
			}
			for _, name := range []string{".core-was-running", ".core-previous"} {
				if _, err = os.Stat(filepath.Join(r, name)); !os.IsNotExist(err) {
					t.Fatal("transaction retained", name, err)
				}
			}
		})
	}
}

// A known conflict is not a corrupt payload. The platform confirms its own
// daemon stopped before returning the sentinel, whether this happens at start
// or while waiting for LocalAPI. No second start of the old version is allowed.
type conflictFixture struct {
	fake
	phase      string
	stopReason error
}

func (s *conflictFixture) start() error {
	s.starts++
	if s.phase == "start" {
		s.live = false
		return fmt.Errorf("%w: manual action required", s.stopReason)
	}
	s.live = true
	return nil
}
func (s *conflictFixture) healthy() error {
	if s.phase == "health" {
		s.live = false
		return fmt.Errorf("%w: manual action required", s.stopReason)
	}
	return nil
}

func TestConflictCommitAndRecover(t *testing.T) {
	for _, reason := range []error{errCoreConflict, errCoreStopped} {
		for _, phase := range []string{"start", "health"} {
			for _, recover := range []bool{false, true} {
				r, n := fixture(t)
				s := &conflictFixture{fake: fake{live: true}, phase: phase, stopReason: reason}
				if recover {
					write(t, filepath.Join(r, ".core-was-running"), []byte("true"))
					if e := os.Rename(filepath.Join(r, "core"), filepath.Join(r, ".core-previous")); e != nil {
						t.Fatal(e)
					}
					if e := recoverCore(r, s); e != nil {
						t.Fatal(e)
					}
				} else if e := swap(r, n, s); e != nil {
					t.Fatal(e)
				}
				b, _ := os.ReadFile(filepath.Join(r, "core", "identity"))
				want := "next"
				if recover {
					want = "core"
				}
				if string(b) != want || s.live || s.starts != 1 || s.stops != 1 {
					t.Fatal(phase, recover, s, string(b))
				}
				for _, name := range []string{".core-was-running", ".core-previous"} {
					if _, e := os.Stat(filepath.Join(r, name)); !os.IsNotExist(e) {
						t.Fatal("conflict left transaction", name)
					}
				}
			}
		}
	}
}

func TestArchiveBoundary(t *testing.T) {
	for _, n := range []string{"../escape", "extra", "tailscale/../state"} {
		p := t.TempDir()
		var b bytes.Buffer
		z := zip.NewWriter(&b)
		w, _ := z.Create(n)
		w.Write([]byte("x"))
		z.Close()
		file := filepath.Join(p, "fixture.zip")
		write(t, file, b.Bytes())
		if e := unpack(file, p, Version{"1.1.1", 1}); e == nil {
			t.Fatal(n)
		}
	}
}
func TestChannel(t *testing.T) {
	k := runtime.GOOS + "-" + runtime.GOARCH
	f := signedTestFeed(t, Feed{Schema: 1, Repo: repo, Status: "published", Version: "1.106.6", Revision: 1, Assets: map[string]Asset{k: {1, strings.Repeat("a", 64)}}, Protocol: coreProtocol})
	n, _, addr, e := f.release()
	if e != nil || !strings.Contains(addr, "/releases/download/core/tailnova-core-"+k+"-v1.106.6-r1.zip") || !n.after(Version{"1.106.6", 0}) || n.after(Version{"1.110.0", 0}) {
		t.Fatal(addr, e)
	}
	for _, v := range []string{"../bad", "1.0.1-alpha", "1.01.1", "99999999.0.0"} {
		f.Version = v
		if _, _, _, e := f.release(); e == nil {
			t.Fatal(v)
		}
	}
	for _, s := range []string{"http://github.com", "https://evil.org/", "https://github.com:8888/", "https://user@github.com/"} {
		u, _ := url.Parse(s)
		if trusted(u) {
			t.Fatal(s)
		}
	}
}

type wire func(*http.Request) (*http.Response, error)

func (w wire) RoundTrip(q *http.Request) (*http.Response, error) { return w(q) }
func signedTestFeed(t *testing.T, f Feed) Feed {
	t.Helper()
	old := releasePublicKey
	pub, priv, _ := ed25519.GenerateKey(nil)
	releasePublicKey = hex.EncodeToString(pub)
	t.Cleanup(func() { releasePublicKey = old })
	f.Signature = base64.StdEncoding.EncodeToString(ed25519.Sign(priv, feedSigningBytes(f)))
	return f
}
func channel(t *testing.T, f Feed, data []byte) *int {
	f = signedTestFeed(t, f)
	t.Helper()
	calls := 0
	old := httpClient
	httpClient = &http.Client{Transport: wire(func(req *http.Request) (*http.Response, error) {
		b := data
		if req.URL.String() == feedURL {
			b, _ = json.Marshal(f)
		} else {
			_, _, uri, e := f.release()
			if e != nil || req.URL.String() != uri {
				return nil, fmt.Errorf("unexpected URL %s", req.URL)
			}
			calls++
		}
		return &http.Response{StatusCode: 200, Body: io.NopCloser(bytes.NewReader(b)), ContentLength: int64(len(b)), Header: make(http.Header)}, nil
	})}
	t.Cleanup(func() { httpClient = old })
	return &calls
}
func base(t *testing.T, v string) (string, Feed) {
	r := t.TempDir()
	os.Mkdir(filepath.Join(r, "core"), 0755)
	s := Seed{Protocol: coreProtocol, Target: []string{runtime.GOOS, runtime.GOARCH}}
	s.Lock.Version = v
	b, _ := json.Marshal(s)
	write(t, filepath.Join(r, "core", "seed.json"), b)
	return r, Feed{Schema: 1, Repo: repo, Status: "published", Version: v, Revision: 1, Protocol: coreProtocol}
}
func TestBadChecksumNoServiceStop(t *testing.T) {
	r, f := base(t, "1.106.6")
	f.Assets = map[string]Asset{runtime.GOOS + "-" + runtime.GOARCH: {3, strings.Repeat("0", 64)}}
	calls := channel(t, f, []byte("bad"))
	s := &fake{live: true}
	if e := runUpdate(r, "--check", s, fixtureLock); e != nil || *calls != 0 {
		t.Fatal(e, *calls)
	}
	if e := runUpdate(r, "", s, fixtureLock); e == nil || s.stops != 0 || *calls != 1 {
		t.Fatal(e, s, *calls)
	}
}
func TestOldCoreProtocolAndSignature(t *testing.T) {
	r, f := base(t, "1.106.6")
	f.Version = "1.106.7"
	f.Protocol = 4
	f.Assets = map[string]Asset{runtime.GOOS + "-" + runtime.GOARCH: {3, strings.Repeat("0", 64)}}
	calls := channel(t, f, nil)
	svc := &fake{live: true}
	if err := runUpdate(r, "", svc, fixtureLock); err == nil || *calls != 0 || svc.stops != 0 {
		t.Fatal(err, *calls, svc)
	}
	f.Protocol = coreProtocol
	f = signedTestFeed(t, f)
	if _, _, _, e := f.release(); e != nil {
		t.Fatal(e)
	}
	f.Revision++
	if _, _, _, e := f.release(); e == nil {
		t.Fatal("tampered signature accepted")
	}
}
func TestNoDowngrade(t *testing.T) {
	r, f := base(t, "1.106.6")
	f.Version = "1.100.0"
	f.Assets = map[string]Asset{runtime.GOOS + "-" + runtime.GOARCH: {3, strings.Repeat("0", 64)}}
	calls := channel(t, f, nil)
	s := &fake{live: true}
	if e := runUpdate(r, "", s, fixtureLock); e != nil || s.stops != 0 || *calls != 0 {
		t.Fatal(e, s, *calls)
	}
}

// Test-only in-memory HTTP responses: no CLI, environment, or configuration
// option in the installed updater can override a release URL or skip checks.
func TestReleaseArchive(t *testing.T) {
	path := os.Getenv("TAILNOVA_TEST_ARCHIVE")
	if path == "" {
		t.Skip("supply a locally built release candidate ZIP")
	}
	data, e := os.ReadFile(path)
	if e != nil {
		t.Fatal(e)
	}
	z, e := zip.OpenReader(path)
	if e != nil {
		t.Fatal(e)
	}
	defer z.Close()
	var actual Seed
	for _, v := range z.File {
		if v.Name == "seed.json" {
			fp, _ := v.Open()
			e = json.NewDecoder(fp).Decode(&actual)
			fp.Close()
			if e != nil {
				t.Fatal(e)
			}
		}
	}
	r, f := base(t, actual.Lock.Version)
	f.Revision = actual.Revision
	f.Assets = map[string]Asset{runtime.GOOS + "-" + runtime.GOARCH: {int64(len(data)), fmt.Sprintf("%x", sha256.Sum256(data))}}
	calls := channel(t, f, data)
	s := &fake{live: true}
	if e = runUpdate(r, "", s, fixtureLock); e != nil {
		t.Fatal(e)
	}
	if runtime.GOOS == "linux" {
		for _, name := range append(files(), "seed.json", "") {
			want := os.FileMode(0644)
			if name == "" || strings.HasPrefix(name, "tailscale") {
				want = 0755
			}
			info, err := os.Stat(filepath.Join(r, "core", name))
			if err != nil || info.Mode().Perm() != want {
				t.Fatalf("mode of %q should be %o: %v %v", name, want, info, err)
			}
		}
	}
	_, v, e := loadSeed(filepath.Join(r, "core"))
	if e != nil || v.Revision != f.Revision || s.starts != 1 {
		t.Fatal(v, e, s)
	}
	if e = runUpdate(r, "", s, fixtureLock); e != nil || *calls != 1 || s.starts != 1 {
		t.Fatal(e, *calls, s)
	}
	ctx, c := context.WithTimeout(context.Background(), 15*time.Second)
	defer c()
	o, e := exec.CommandContext(ctx, filepath.Join(r, "core", files()[0]), "version").CombinedOutput()
	if e != nil || !bytes.Contains(o, []byte(actual.Lock.Version)) {
		t.Fatal(e, string(o))
	}
	t.Logf("installed CLI identifies as %s", actual.Lock.Version)
}

// No host package manager or service is touched by fixture transactions.
func fixtureLock(_ string, _ bool) (func(), error) { return func() {}, nil }

func TestBundledDaemonIdentity(t *testing.T) {
	if !daemonVersion("Daemon: 1.2.3-TailNova-ABI1", "1.2.3-TailNova-ABI1") {
		t.Fatal("bundled daemon version not detected")
	}
	for _, value := range []string{"Daemon: 1.2.3", "Daemon: 1.2.3-TailNova-ABI4", "Daemon: 1.2.2-TailNova-ABI1", "Client: 1.2.3-TailNova-ABI1"} {
		if daemonVersion(value, "1.2.3-TailNova-ABI1") {
			t.Fatalf("accepted foreign or wrong daemon: %s", value)
		}
	}
}
