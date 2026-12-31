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

func TestOfficialConflictStates(t *testing.T) {
	for _, state := range []string{"active", "activating", "deactivating", "reloading", "maintenance", "refreshing"} {
		if !officialConflictState(state) {
			t.Fatalf("missed active state %q", state)
		}
	}
	for _, state := range []string{"inactive", "failed", "enabled", "active-extra", ""} {
		if officialConflictState(state) {
			t.Fatalf("false conflict %q", state)
		}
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

// dpkg unlinks the old executable inode while the process is still alive.
// Exercise /proc against a disposable process, not an actual daemon.
func TestDetectReplacedRunningDaemonImage(t *testing.T) {
	sleep, err := exec.LookPath("sleep")
	if err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(sleep)
	if err != nil {
		t.Fatal(err)
	}
	dir := t.TempDir()
	image, next := filepath.Join(dir, "tailscaled"), filepath.Join(dir, "next")
	for _, path := range []string{image, next} {
		if err = os.WriteFile(path, data, 0700); err != nil {
			t.Fatal(err)
		}
	}
	proc := exec.Command(image, "60")
	if err = proc.Start(); err != nil {
		t.Fatal(err)
	}
	defer func() {
		if proc.ProcessState == nil {
			_ = proc.Process.Kill()
			_ = proc.Wait()
		}
	}()
	if err = os.Rename(next, image); err != nil {
		t.Fatal(err)
	}
	exe, err := os.Readlink(fmt.Sprintf("/proc/%d/exe", proc.Process.Pid))
	if err != nil || exe != image+" (deleted)" {
		t.Fatal("expected replaced executable", exe, err)
	}
	procRoot := t.TempDir()
	pid := fmt.Sprint(proc.Process.Pid)
	if err := os.Symlink(filepath.Join("/proc", pid), filepath.Join(procRoot, pid)); err != nil {
		t.Fatal(err)
	}
	if live, err := daemonExists(image, procRoot); err != nil || !live {
		t.Fatal("old inode was not detected", live, err)
	}
	if err = proc.Process.Kill(); err != nil {
		t.Fatal(err)
	}
	_ = proc.Wait()
	if err = waitDaemonExit(image, procRoot); err != nil {
		t.Fatal(err)
	}
}

// The package path must never mutate an official service. Calls are simulated.
func TestPackageServiceTransitions(t *testing.T) {
	startFailure := errors.New("mock start failure")
	stopFailure := errors.New("mock stop failure")
	healthFailure := errors.New("mock health failure")
	residualFailure := errors.New("mock daemon still running")
	for _, c := range []struct {
		name, action, official, result                               string
		queryFailed, runningInitially, runningOnStart, stopsInHealth bool
		stopErr, startErr, healthErr, waitErr, wantErr               error
		wantStop, wantStart, wantHealth, wantWait                    bool
	}{
		{name: "fresh healthy", action: "configure-fresh", official: "inactive", runningOnStart: true, wantStart: true, wantHealth: true},
		{name: "fresh official active", action: "configure-fresh", official: "active", wantWait: true},
		{name: "fresh official query fails", action: "configure-fresh", queryFailed: true, result: "Result=exec-condition\nExecMainStatus=0", wantStart: true, wantWait: true},
		{name: "fresh official starts and stops before status queried", action: "configure-fresh", official: "inactive", result: "Result=success\nExecMainStatus=78", wantStart: true, wantWait: true},
		{name: "fresh official conflict during health check", action: "configure-fresh", official: "inactive", runningOnStart: true, stopsInHealth: true, result: "Result=success\nExecMainStatus=78", wantStart: true, wantHealth: true, wantWait: true},
		{name: "fresh true start failure", action: "configure-fresh", official: "inactive", result: "Result=exit-code\nExecMainStatus=1", startErr: startFailure, wantErr: startFailure, wantStart: true},
		{name: "fresh true health failure", action: "configure-fresh", official: "inactive", runningOnStart: true, healthErr: healthFailure, wantErr: healthFailure, wantStart: true, wantHealth: true},
		{name: "fresh conflict but residual daemon", action: "configure-fresh", official: "active", waitErr: residualFailure, wantErr: residualFailure, wantWait: true},
		{name: "upgrade running", action: "configure-upgrade", official: "inactive", runningInitially: true, runningOnStart: true, wantStop: true, wantStart: true, wantHealth: true, wantWait: true},
		{name: "upgrade stopped", action: "configure-upgrade", official: "inactive", wantWait: true},
		{name: "upgrade stopped with official", action: "configure-upgrade", official: "active", wantWait: true},
		{name: "upgrade running with official", action: "configure-upgrade", official: "active", runningInitially: true, wantStop: true, wantWait: true},
		{name: "upgrade stop error", action: "configure-upgrade", runningInitially: true, stopErr: stopFailure, wantErr: stopFailure, wantStop: true},
		{name: "upgrade residual old daemon", action: "configure-upgrade", runningInitially: true, waitErr: residualFailure, wantErr: residualFailure, wantStop: true, wantWait: true},
		{name: "upgrade stopped but orphaned core", action: "configure-upgrade", waitErr: residualFailure, wantErr: residualFailure, wantWait: true},
		{name: "upgrade start error", action: "configure-upgrade", official: "inactive", runningInitially: true, result: "Result=exit-code\nExecMainStatus=1", startErr: startFailure, wantErr: startFailure, wantStop: true, wantStart: true, wantWait: true},
		{name: "upgrade wrong daemon version", action: "configure-upgrade", official: "inactive", runningInitially: true, runningOnStart: true, healthErr: healthFailure, wantErr: healthFailure, wantStop: true, wantStart: true, wantHealth: true, wantWait: true},
		{name: "upgrade conflict during health", action: "configure-upgrade", official: "inactive", runningInitially: true, runningOnStart: true, stopsInHealth: true, result: "Result=success\nExecMainStatus=78", wantStop: true, wantStart: true, wantHealth: true, wantWait: true},
	} {
		t.Run(c.name, func(t *testing.T) {
			st := unitState{present: true, startable: true, running: c.runningInitially}
			var calls []string
			stopped, started, healthy, waited := false, false, false, false
			s := linuxServiceOperations{
				restartMarker: filepath.Join(t.TempDir(), "restart"),
				command: func(args ...string) (string, error) {
					calls = append(calls, strings.Join(args, " "))
					switch strings.Join(args, " ") {
					case "daemon-reload", "enable " + coreUnit:
						return "", nil
					case "stop " + coreUnit:
						stopped = true
						if c.stopErr == nil {
							st.running = false
						}
						return "", c.stopErr
					case "start " + coreUnit:
						if c.action == "configure-upgrade" && (!stopped || !waited) {
							t.Fatal("new core started before previous process exited")
						}
						started = true
						st.running = c.runningOnStart
						return "", c.startErr
					case "show --property=ActiveState --value tailscaled.service":
						if c.queryFailed {
							return "", errors.New("mock official state error")
						}
						return c.official, nil
					case "show -p Result -p ExecMainStatus " + coreUnit:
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
			err := s.packageService(c.action)
			if !errors.Is(err, c.wantErr) {
				t.Fatalf("package error %v, want %v", err, c.wantErr)
			}
			if stopped != c.wantStop || started != c.wantStart || healthy != c.wantHealth || waited != c.wantWait {
				t.Fatalf("stop/start/health/wait %t/%t/%t/%t, want %t/%t/%t/%t; calls=%v", stopped, started, healthy, waited, c.wantStop, c.wantStart, c.wantHealth, c.wantWait, calls)
			}
			if c.action == "configure-upgrade" {
				if len(calls) == 0 || calls[0] != "daemon-reload" {
					t.Fatalf("upgrade did not reload unit: %v", calls)
				}
				for _, call := range calls {
					if call == "enable "+coreUnit {
						t.Fatal("upgrade changed boot policy")
					}
				}
				if !c.runningInitially && !reflect.DeepEqual(calls, []string{"daemon-reload"}) {
					t.Fatalf("upgrade changed stopped service: %v", calls)
				}
			}
			if c.name == "upgrade start error" {
				c.startErr = nil
				c.runningOnStart = true
				started, waited = false, false
				if err := s.packageService(c.action); err != nil || !started || !healthy || !st.running {
					t.Fatalf("retry did not restore and verify service: %v, calls=%v", err, calls)
				}
				if _, err := os.Stat(s.restartMarker); !os.IsNotExist(err) {
					t.Fatalf("restart marker left after successful retry: %v", err)
				}
			}
			if c.action == "configure-fresh" && (len(calls) < 2 || calls[0] != "daemon-reload" || calls[1] != "enable "+coreUnit) {
				t.Fatalf("fresh setup order: %v", calls)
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
