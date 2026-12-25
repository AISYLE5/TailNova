// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"reflect"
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

// Exercise exact systemctl ActiveState values and the read-only installer query
// without contacting the host system manager.
func TestOfficialConflictWarning(t *testing.T) {
	cases := []struct {
		state  string
		failed bool
		want   bool
	}{
		{state: "active", want: true},
		{state: "activating", want: true},
		{state: "deactivating", want: true},
		{state: "reloading", want: true},
		{state: "inactive"},
		{state: "failed"},
		{state: "maintenance", want: true},
		{state: "refreshing", want: true},
		{state: "enabled"},
		{state: "enabled-runtime"},
		{state: "active-extra"},
		{state: "inactive\nUnitFileState=enabled"},
		{state: "ActiveState=active"},
		{state: ""},
		{state: "active", failed: true},
	}
	for _, c := range cases {
		t.Run(fmt.Sprintf("%s-error-%t", c.state, c.failed), func(t *testing.T) {
			var output bytes.Buffer
			calls := 0
			warnOfficialConflict(func(args ...string) (string, error) {
				calls++
				if !reflect.DeepEqual(args, []string{"show", "--property=ActiveState", "--value", "tailscaled.service"}) {
					t.Fatalf("unexpected systemctl command: %q", args)
				}
				if c.failed {
					return c.state, errors.New("lookup failed")
				}
				return c.state, nil
			}, &output)
			if calls != 1 {
				t.Fatalf("query count %d", calls)
			}
			if c.want {
				if !strings.Contains(output.String(), "sudo systemctl stop tailscaled.service") || !strings.Contains(output.String(), "sudo systemctl start tailnova-core.service") {
					t.Fatalf("missing conditional manual advice: %q", output.String())
				}
			} else if output.Len() != 0 {
				t.Fatalf("false conflict: %q", output.String())
			}
		})
	}
}

func TestCoreConflictStopped(t *testing.T) {
	for _, c := range []struct {
		result string
		want   bool
	}{
		{"Result=exec-condition\nExecMainStatus=0", true},
		{"Result=success\nExecMainStatus=78", true},
		{"Result=exit-code\nExecMainStatus=1", false},
		{"Result=success\nExecMainStatus=0", false},
	} {
		var output bytes.Buffer
		query := func(args ...string) (string, error) {
			if args[len(args)-1] == "tailscaled.service" {
				return "inactive", nil
			}
			if !reflect.DeepEqual(args, []string{"show", "-p", "Result", "-p", "ExecMainStatus", coreUnit}) {
				t.Fatalf("unexpected query: %q", args)
			}
			return c.result, nil
		}
		if got := coreConflictStopped(query, &output); got != c.want {
			t.Fatalf("result %q: %v", c.result, got)
		}
	}
}

// The package path uses the same decisions as the core updater, with only
// non-fatal diagnostics discarded. All service manager calls are simulated.
func TestPackageServiceSilent(t *testing.T) {
	startFailure := errors.New("mock start failure")
	healthFailure := errors.New("mock health failure")
	residualFailure := errors.New("mock daemon still running")
	for _, c := range []struct {
		name, action, official, result                               string
		queryFailed, runningInitially, runningOnStart, stopsInHealth bool
		startErr, healthErr, waitErr, wantErr                        error
		wantStart, wantHealth, wantWait                              bool
	}{
		{name: "fresh healthy", action: "configure-fresh", official: "inactive", runningOnStart: true, wantStart: true, wantHealth: true},
		{name: "fresh official active", action: "configure-fresh", official: "active", wantWait: true},
		{name: "fresh official activating", action: "configure-fresh", official: "activating", wantWait: true},
		{name: "fresh official deactivating", action: "configure-fresh", official: "deactivating", wantWait: true},
		{name: "fresh official reloading", action: "configure-fresh", official: "reloading", wantWait: true},
		{name: "fresh official refreshing", action: "configure-fresh", official: "refreshing", wantWait: true},
		{name: "fresh official maintenance", action: "configure-fresh", official: "maintenance", wantWait: true},
		{name: "fresh official state unknown", action: "configure-fresh", official: "unknown", result: "Result=exec-condition\nExecMainStatus=0", wantStart: true, wantWait: true},
		{name: "fresh official query fails", action: "configure-fresh", queryFailed: true, result: "Result=exec-condition\nExecMainStatus=0", wantStart: true, wantWait: true},
		{name: "fresh official starts and stops before status queried", action: "configure-fresh", official: "inactive", result: "Result=success\nExecMainStatus=78", wantStart: true, wantWait: true},
		{name: "fresh official conflict during health check", action: "configure-fresh", official: "inactive", runningOnStart: true, stopsInHealth: true, result: "Result=success\nExecMainStatus=78", wantStart: true, wantHealth: true, wantWait: true},
		{name: "fresh true start failure", action: "configure-fresh", official: "inactive", result: "Result=exit-code\nExecMainStatus=1", startErr: startFailure, wantErr: startFailure, wantStart: true},
		{name: "fresh true health failure", action: "configure-fresh", official: "inactive", runningOnStart: true, healthErr: healthFailure, wantErr: healthFailure, wantStart: true, wantHealth: true},
		{name: "fresh conflict but residual daemon", action: "configure-fresh", official: "active", waitErr: residualFailure, wantErr: residualFailure, wantWait: true},
		{name: "upgrade running", action: "configure-upgrade", official: "inactive", runningInitially: true},
		{name: "upgrade running with official", action: "configure-upgrade", official: "active", runningInitially: true},
		{name: "upgrade stopped", action: "configure-upgrade", official: "active"},
	} {
		t.Run(c.name, func(t *testing.T) {
			capture, err := os.CreateTemp(t.TempDir(), "package-output")
			if err != nil {
				t.Fatal(err)
			}
			defer capture.Close()
			oldOut, oldErr := os.Stdout, os.Stderr
			os.Stdout, os.Stderr = capture, capture
			defer func() { os.Stdout, os.Stderr = oldOut, oldErr }()
			st := unitState{present: true, startable: true, running: c.runningInitially}
			var calls []string
			started, healthy, waited := false, false, false
			s := linuxServiceOperations{
				command: func(args ...string) (string, error) {
					calls = append(calls, strings.Join(args, " "))
					switch {
					case reflect.DeepEqual(args, []string{"daemon-reload"}):
						return "", nil
					case reflect.DeepEqual(args, []string{"enable", coreUnit}):
						return "", nil
					case reflect.DeepEqual(args, []string{"start", coreUnit}):
						started = true
						st.running = c.runningOnStart
						return "", c.startErr
					case reflect.DeepEqual(args, []string{"show", "--property=ActiveState", "--value", "tailscaled.service"}):
						if c.queryFailed {
							return "", errors.New("mock official state error")
						}
						return c.official, nil
					case reflect.DeepEqual(args, []string{"show", "-p", "Result", "-p", "ExecMainStatus", coreUnit}):
						return c.result, nil
					default:
						t.Fatalf("forbidden or unexpected service command: %q", args)
						return "", nil
					}
				},
				state:    func() (unitState, error) { return st, nil },
				waitExit: func() error { waited = true; return c.waitErr },
				health: func(check func() error) error {
					healthy = true
					if c.stopsInHealth {
						st.running = false
						return check()
					}
					return c.healthErr
				},
			}
			err = s.packageService(c.action)
			os.Stdout, os.Stderr = oldOut, oldErr
			if !errors.Is(err, c.wantErr) {
				t.Fatalf("package error %v, want %v", err, c.wantErr)
			}
			if started != c.wantStart || healthy != c.wantHealth || waited != c.wantWait {
				t.Fatalf("start/health/wait %t/%t/%t, want %t/%t/%t; calls=%v", started, healthy, waited, c.wantStart, c.wantHealth, c.wantWait, calls)
			}
			if c.action == "configure-upgrade" && !reflect.DeepEqual(calls, []string{"daemon-reload"}) {
				t.Fatalf("upgrade changed service or reported status: %v", calls)
			}
			if c.action == "configure-fresh" && (len(calls) < 2 || calls[0] != "daemon-reload" || calls[1] != "enable "+coreUnit) {
				t.Fatalf("fresh setup order: %v", calls)
			}
			content, err := os.ReadFile(capture.Name())
			if err != nil || len(content) != 0 {
				t.Fatalf("package diagnostics must be silent: %q, %v", content, err)
			}
		})
	}
}

func TestPackageServiceRemoveStillBlocksRunning(t *testing.T) {
	s := linuxServiceOperations{
		state:   func() (unitState, error) { return unitState{present: true, running: true, startable: true}, nil },
		command: func(...string) (string, error) { t.Fatal("running service must not be manipulated"); return "", nil },
	}
	if err := s.packageService("remove"); err == nil || !strings.Contains(err.Error(), "stop tailnova-core.service manually") {
		t.Fatalf("expected real removal error, got %v", err)
	}
}
