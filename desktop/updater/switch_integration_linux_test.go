// SPDX-License-Identifier: BSD-3-Clause
// Real systemd user-manager transactions with unique dummy sleep units only.
package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

type fixtureUnits struct {
	pending           map[string]bool
	prefix, failCheck string
	original          uint32
}

func (u *fixtureUnits) name(k string) string { return u.prefix + k + ".service" }
func (u *fixtureUnits) ctl(args ...string) (string, error) {
	b, e := exec.Command("/usr/bin/systemctl", append([]string{"--user"}, args...)...).CombinedOutput()
	if e != nil {
		return "", fmt.Errorf("fixture systemctl %v: %w: %s", args, e, b)
	}
	return strings.TrimSpace(string(b)), nil
}
func (u *fixtureUnits) state(k string) (unitState, error) {
	b, e := u.ctl("show", "-p", "ActiveState", "--value", u.name(k))
	if e != nil {
		return unitState{}, e
	}
	m, e := u.mode(k)
	if e != nil {
		return unitState{}, e
	}
	switch b {
	case "active":
		return unitState{true, true, m != modeDisabled}, nil
	case "inactive", "failed":
		return unitState{true, false, m != modeDisabled}, nil
	}
	return unitState{}, fmt.Errorf("unexpected fixture unit state %s", b)
}
func (u *fixtureUnits) mode(k string) (uint32, error) {
	if u.pending[k] {
		return modeDisabled, nil
	}
	v, e := u.ctl("show", "-p", "UnitFileState", "--value", u.name(k))
	if e != nil {
		return 0, e
	}
	return linuxMode(v)
}
func (u *fixtureUnits) setMode(k string, m uint32) error {
	name := u.name(k)
	old, e := u.mode(k)
	if e != nil {
		return e
	}
	if old == m {
		return nil
	}
	if m == modeDisabled {
		_, e = u.ctl("--no-reload", "mask", name)
		if e == nil {
			u.pending[k] = true
		}
		return e
	}
	if old == modeDisabled {
		if _, e = u.ctl("unmask", name); e != nil {
			return e
		}
	}
	action := "disable"
	if m == modeAutomatic {
		action = "enable"
	}
	_, e = u.ctl(action, name)
	return e
}
func (u *fixtureUnits) enableMode(k string) (uint32, error) {
	if k == "official" && u.original != 0 {
		return u.original, nil
	}
	return modeAutomatic, nil
}
func (u *fixtureUnits) rememberOfficialMode(m uint32) error { u.original = m; return nil }
func (u *fixtureUnits) finishPolicy(k string) error {
	if k == "official" {
		u.original = 0
	}
	return nil
}
func (u *fixtureUnits) change(k string, on bool) error {
	action := "stop"
	if on {
		action = "start"
	}
	_, e := u.ctl(action, u.name(k))
	if e == nil && !on && u.pending[k] {
		_, e = u.ctl("daemon-reload")
		if e == nil {
			delete(u.pending, k)
		}
	}
	return e
}
func (u *fixtureUnits) prepare(string) error { return nil }
func (u *fixtureUnits) check(k string) error {
	if u.failCheck == k {
		return fmt.Errorf("simulated readiness failure")
	}
	s, e := u.state(k)
	if e != nil {
		return e
	}
	other, e := u.state(opposite(k))
	if e != nil {
		return e
	}
	if !s.running || !s.startable || other.running || other.startable {
		return fmt.Errorf("fixture not exclusive")
	}
	return nil
}
func TestSystemdUserHandoff(t *testing.T) {
	if os.Getenv("TN_TEST_SWITCH_USER_UNITS") != "1" {
		t.Skip("isolated user-unit integration is opt-in")
	}
	u := &fixtureUnits{pending: map[string]bool{}, prefix: fmt.Sprintf("tn-test-%d-%d-", os.Getpid(), time.Now().UnixNano())}
	runtime := os.Getenv("XDG_RUNTIME_DIR")
	if runtime == "" {
		t.Fatal("missing user manager runtime")
	}
	dir := filepath.Join(runtime, "systemd", "user")
	if e := os.MkdirAll(dir, 0700); e != nil {
		t.Fatal(e)
	}
	for _, k := range []string{"official", "private"} {
		path := filepath.Join(dir, u.name(k))
		f, e := os.OpenFile(path, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
		if e != nil {
			t.Fatal(e)
		}
		_, e = fmt.Fprint(f, "[Service]\nExecStart=/usr/bin/sleep 120\n[Install]\nWantedBy=default.target\n")
		f.Close()
		if e != nil {
			t.Fatal(e)
		}
		t.Cleanup(func() {
			u.ctl("stop", u.name(k))
			u.ctl("unmask", u.name(k))
			u.ctl("disable", u.name(k))
			os.Remove(path)
			u.ctl("daemon-reload")
		})
	}
	if _, e := u.ctl("daemon-reload"); e != nil {
		t.Fatal(e)
	}
	if e := u.setMode("official", modeDisabled); e != nil {
		t.Fatal(e)
	}
	if e := u.change("official", false); e != nil {
		t.Fatal(e)
	}
	if e := u.setMode("private", modeAutomatic); e != nil {
		t.Fatal(e)
	}
	u.original = modeManual
	if e := u.change("private", true); e != nil {
		t.Fatal(e)
	}
	verify := func(on string) {
		t.Helper()
		for _, k := range []string{"official", "private"} {
			s, e := u.state(k)
			if e != nil || s.running != (k == on) || s.startable != (k == on) {
				t.Fatalf("fixture %s: %v %v", k, s, e)
			}
		}
		if _, e := u.ctl("start", u.name(opposite(on))); e == nil {
			t.Fatal("masked service started")
		}
	}
	for _, k := range []string{"official", "private"} {
		if e := handoff(k, u); e != nil {
			t.Fatal(e)
		}
		verify(k)
	}
	u.failCheck = "official"
	if e := handoff("official", u); e == nil {
		t.Fatal("expected readiness failure")
	}
	verify("private")
	if e := u.change("private", false); e != nil {
		t.Fatal(e)
	}
	time.Sleep(300 * time.Millisecond)
	for _, k := range []string{"official", "private"} {
		s, e := u.state(k)
		if e != nil || s.running {
			t.Fatal(s, e)
		}
	}
	u.failCheck = ""
	// A manually stopped unit may be unloaded while the persistent mask is
	// written. Re-selecting the other backend must reload and still succeed.
	if e := handoff("official", u); e != nil {
		t.Fatal(e)
	}
	verify("official")
	if e := u.change("official", false); e != nil {
		t.Fatal(e)
	}
	if e := handoff("private", u); e != nil {
		t.Fatal(e)
	}
	verify("private")
}

func TestPendingSystemdMask(t *testing.T) {
	for _, tc := range []struct {
		name                        string
		reload, mask, owned, vendor bool
		load, active                string
		want                        bool
	}{
		{"cached running vendor", true, true, true, true, "loaded", "active", true},
		{"reloaded inactive mask", true, true, false, true, "masked", "inactive", true},
		{"reloaded failed mask", true, true, false, true, "masked", "failed", true},
		{"already reloaded", false, true, false, true, "masked", "inactive", false},
		{"runtime-only mask", true, false, true, true, "loaded", "active", false},
		{"unknown running masked unit", true, true, false, true, "masked", "active", false},
		{"missing vendor", true, true, false, false, "masked", "inactive", false},
		{"unverified loaded unit", true, true, false, true, "loaded", "inactive", false},
	} {
		if got := pendingSystemdMask(tc.reload, tc.mask, tc.owned, tc.vendor, tc.load, tc.active); got != tc.want {
			t.Errorf("%s: got %v, want %v", tc.name, got, tc.want)
		}
	}
}
