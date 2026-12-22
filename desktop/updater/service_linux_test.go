// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"
)

type isolatedDaemon struct {
	root, state, socket string
	p                   *exec.Cmd
}

func (s *isolatedDaemon) active() (bool, error) { return s.p != nil, nil }
func (s *isolatedDaemon) start() error {
	if s.p != nil {
		return nil
	}
	s.p = exec.Command(filepath.Join(s.root, "core", "tailscaled"), "--tun=userspace-networking", "--port=0", "--no-logs-no-support", "--socket="+s.socket, "--state="+filepath.Join(s.state, "tailscaled.state"), "--statedir="+s.state)
	if e := s.p.Start(); e != nil {
		s.p = nil
		return e
	}
	return nil
}
func (s *isolatedDaemon) stop() error {
	if s.p == nil {
		return nil
	}
	_ = s.p.Process.Signal(os.Interrupt)
	p := s.p
	s.p = nil
	done := make(chan error, 1)
	go func() { done <- p.Wait() }()
	select {
	case <-done:
		return nil
	case <-time.After(8 * time.Second):
		_ = p.Process.Kill()
		<-done
		return nil
	}
}
func (s *isolatedDaemon) healthy() error {
	deadline := time.Now().Add(25 * time.Second)
	var status struct{ BackendState string }
	for time.Now().Before(deadline) {
		ctx, c := context.WithTimeout(context.Background(), 2*time.Second)
		out, e := exec.CommandContext(ctx, filepath.Join(s.root, "core", "tailscale"), "--socket="+s.socket, "status", "--json").Output()
		c()
		if e == nil && json.Unmarshal(out, &status) == nil && (status.BackendState == "NeedsLogin" || status.BackendState == "Stopped") {
			return nil
		}
		time.Sleep(200 * time.Millisecond)
	}
	return fmt.Errorf("private userspace daemon failed to become ready")
}
func TestRunningIsolatedCoreUpgrade(t *testing.T) {
	zip := os.Getenv("TAILNOVA_TEST_ARCHIVE")
	if zip == "" {
		t.Skip("supply locally built archive")
	}
	// No service manager, production socket, or user credentials are accessed.
	r := t.TempDir()
	core := filepath.Join(r, "core")
	if e := os.Mkdir(core, 0700); e != nil {
		t.Fatal(e)
	}
	var f Feed
	manifest, e := os.ReadFile(filepath.Join(filepath.Dir(zip), "desktop-core-update.json"))
	if e != nil {
		t.Fatal(e)
	}
	if e = json.Unmarshal(manifest, &f); e != nil {
		t.Fatal(e)
	}
	v := Version{f.Version, f.Revision}
	if e = unpack(zip, core, v); e != nil {
		t.Fatal(e)
	}
	b, _ := os.ReadFile(filepath.Join(core, "seed.json"))
	var m map[string]any
	json.Unmarshal(b, &m)
	m["revision"] = 0
	b, _ = json.Marshal(m)
	write(t, filepath.Join(core, "seed.json"), b)
	state := filepath.Join(r, "private-state")
	os.Mkdir(state, 0700)
	write(t, filepath.Join(state, "probe"), []byte("unchanged"))
	// A short unix-socket path also works on CI runners with long test directory names.
	sockDir, e := os.MkdirTemp("", "tn-api")
	if e != nil {
		t.Fatal(e)
	}
	defer os.RemoveAll(sockDir)
	s := &isolatedDaemon{root: r, state: state, socket: filepath.Join(sockDir, "s")}
	defer s.stop()
	if e = s.start(); e != nil {
		t.Fatal(e)
	}
	if e = s.healthy(); e != nil {
		t.Fatal(e)
	}
	before := s.p.Process.Pid
	data, e := os.ReadFile(zip)
	if e != nil {
		t.Fatal(e)
	}
	if a := f.Assets["linux-"+runtime.GOARCH]; a.SHA256 != fmt.Sprintf("%x", sha256.Sum256(data)) {
		t.Fatal("not the supplied channel's archive")
	}
	channel(t, f, data)
	if e = runUpdate(r, "", s, fixtureLock); e != nil {
		t.Fatal(e)
	}
	if s.p.Process.Pid == before {
		t.Fatal("did not restart daemon")
	}
	marker, e := os.ReadFile(filepath.Join(state, "probe"))
	if e != nil || strings.TrimSpace(string(marker)) != "unchanged" {
		t.Fatal("lost state")
	}
	t.Logf("isolated running daemon restarted; private LocalAPI healthy and state retained (%s)", v)
}
