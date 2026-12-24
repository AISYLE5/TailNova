// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"reflect"
	"testing"
)

type fakeHandoff struct {
	states      map[string]unitState
	log         []string
	fail        string
	checkFail   string
	prepareFail string
	checks      []string
}

func (f *fakeHandoff) state(k string) (unitState, error) { return f.states[k], nil }
func (f *fakeHandoff) prepare(k string) error {
	if f.prepareFail == k {
		return missingCore
	}
	return nil
}
func (f *fakeHandoff) change(k string, on bool) error {
	a := "stop "
	if on {
		a = "start "
	}
	op := a + k
	f.log = append(f.log, op)
	if f.fail == op {
		return errors.New("failed operation")
	}
	v := f.states[k]
	v.running = on
	f.states[k] = v
	return nil
}
func (f *fakeHandoff) check(k string) error {
	f.checks = append(f.checks, k)
	if f.checkFail == k || f.checkFail == "both" {
		return errors.New("not ready")
	}
	return nil
}
func TestDaemonIdentity(t *testing.T) {
	for _, c := range []struct {
		output, expected string
		ok               bool
	}{
		{"Client: 1.2.3\nDaemon: 1.2.3-TailNova\r\n", "1.2.3-TailNova", true},
		{"Client: 1.2.3\nDaemon: 1.2.3\n", "1.2.3-TailNova", false},
		{"Daemon: 1.104.7\n", "", true},
		{"Daemon: 1.2.3-TailNova\n", "", false},
		{"Client: 1.2.3\n", "", false},
		{"Daemon: \n", "", false},
	} {
		if daemonVersion(c.output, c.expected) != c.ok {
			t.Fatalf("%q", c.output)
		}
	}
}

type policyFixture struct {
	fakeHandoff
	modes      map[string]uint32
	pending    string
	remembered []uint32
}

func (f *policyFixture) mode(k string) (uint32, error) { return f.modes[k], nil }
func (f *policyFixture) setMode(k string, m uint32) error {
	f.log = append(f.log, fmt.Sprintf("mode %s %d", k, m))
	f.modes[k] = m
	st := f.states[k]
	st.startable = m != modeDisabled
	f.states[k] = st
	return nil
}
func (f *policyFixture) enableMode(k string) (uint32, error) {
	if k == "official" {
		return modeManual, nil
	}
	return modeAutomatic, nil
}
func (f *policyFixture) finishPolicy(k string) error { return nil }
func (f *policyFixture) rememberOfficialMode(m uint32) error {
	f.remembered = append(f.remembered, m)
	return nil
}
func (f *policyFixture) change(k string, on bool) error {
	if on && (f.states[opposite(k)].startable || f.states[opposite(k)].running) {
		return errors.New("overlapping enabled or running cores")
	}
	if !on && f.states[k].startable && f.states[opposite(k)].startable {
		return errors.New("stopping a restartable core")
	}
	if !on && f.pending == k {
		return errors.New("old worker has not exited")
	}
	return f.fakeHandoff.change(k, on)
}
func TestExclusiveHandoff(t *testing.T) {
	fresh := func() *policyFixture {
		return &policyFixture{fakeHandoff: fakeHandoff{states: map[string]unitState{"official": {true, true, true}, "private": {true, false, false}}}, modes: map[string]uint32{"official": modeManual, "private": modeDisabled}}
	}
	f := fresh()
	if e := handoff("private", f); e != nil {
		t.Fatal(e, f.log)
	}
	if !reflect.DeepEqual(f.log, []string{"mode official 4", "stop official", "mode private 2", "start private"}) {
		t.Fatal(f.log)
	}
	if e := handoff("official", f); e != nil {
		t.Fatal(e, f.log)
	}
	if f.modes["official"] != modeManual || f.modes["private"] != modeDisabled || !f.states["official"].running || f.states["private"].running {
		t.Fatal(f)
	}
	f = fresh()
	f.checkFail = "private"
	if e := handoff("private", f); !errors.Is(e, switchRestored) || f.states["private"].running || f.modes["private"] != modeDisabled || !f.states["official"].running || f.modes["official"] != modeManual {
		t.Fatal(e, f)
	}
	f = fresh()
	f.pending = "official"
	if e := handoff("private", f); e == nil || f.states["private"].running || f.modes["private"] != modeDisabled {
		t.Fatal(e, f)
	}
	// Existing double-auto boot configuration is normalized even if the target
	// is already running. Never start the private worker as a standby.
	f = fresh()
	f.modes["private"] = modeAutomatic
	f.states["private"] = unitState{true, false, true}
	if e := handoff("official", f); e != nil || f.modes["private"] != modeDisabled {
		t.Fatal(e, f)
	}
}

func TestExclusiveRollbackBothInitiallyStopped(t *testing.T) {
	f := &policyFixture{fakeHandoff: fakeHandoff{states: map[string]unitState{"official": {true, false, false}, "private": {true, false, false}}, checkFail: "official"}, modes: map[string]uint32{"official": modeDisabled, "private": modeDisabled}}
	if e := handoff("official", f); !errors.Is(e, switchRestored) || f.states["official"].running || f.states["private"].running || f.modes["official"] != modeDisabled || f.modes["private"] != modeDisabled || len(f.remembered) != 0 {
		t.Fatal(e, f)
	}
	f = &policyFixture{fakeHandoff: fakeHandoff{states: map[string]unitState{"private": {true, false, false}}, checkFail: "private"}, modes: map[string]uint32{"private": modeDisabled}}
	if e := handoff("private", f); !errors.Is(e, switchRestored) || f.states["private"].running || f.modes["private"] != modeDisabled {
		t.Fatal(e, f)
	}
}

func TestExclusivePreflightAndPackageSelection(t *testing.T) {
	original := func() *policyFixture {
		return &policyFixture{fakeHandoff: fakeHandoff{states: map[string]unitState{
			"official": {true, false, true}, "private": {true, true, false}},
		}, modes: map[string]uint32{"official": modeManual, "private": modeDisabled}}
	}
	f := original()
	f.prepareFail = "official"
	if e := handoff("official", f); !errors.Is(e, missingCore) || len(f.log) != 0 {
		t.Fatal(e, f.log)
	}
	f = original()
	f.states["official"] = unitState{}
	if e := handoff("official", f); !errors.Is(e, missingCore) || len(f.log) != 0 {
		t.Fatal(e, f.log)
	}
	// Installer must not start a deliberately stopped official service.
	f = original()
	f.states["private"] = unitState{true, false, true}
	f.modes["private"] = modeAutomatic
	if e := handoffTo("official", f, false, false, 0); e != nil || f.states["official"].running || f.states["private"].running || f.modes["private"] != modeDisabled {
		t.Fatal(e, f)
	}
	// A selected running private daemon is restarted only after the official
	// service is blocked, even when its pre-upgrade startup mode was unsafe.
	f = original()
	f.states["private"] = unitState{true, true, true}
	f.modes["private"] = modeAutomatic
	if e := handoffTo("private", f, true, true, 0); e != nil || !f.states["private"].running || f.modes["official"] != modeDisabled {
		t.Fatal(e, f)
	}
	f = original()
	f.states["private"] = unitState{true, true, true}
	f.modes["private"] = modeAutomatic
	f.fail = "start official"
	if e := handoff("official", f); !errors.Is(e, switchRestored) || !f.states["private"].running || f.modes["official"] != modeDisabled {
		t.Fatal(e, f)
	}
}
