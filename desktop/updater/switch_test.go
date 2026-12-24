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
	onStop      bool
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
	if !on && k == "official" && f.onStop {
		v = f.states["private"]
		v.running = true
		f.states["private"] = v
	}
	return nil
}
func (f *fakeHandoff) check(k string) error {
	f.checks = append(f.checks, k)
	if f.checkFail == k || f.checkFail == "both" {
		return errors.New("not ready")
	}
	return nil
}
func TestInteractiveHandoff(t *testing.T) {
	for _, tc := range []struct {
		name, target       string
		off, priv, restart bool
		ops                []string
	}{

		{"linux to official", "official", false, true, false, []string{"stop private", "start official"}},

		{"linux automatic resume", "private", true, false, true, []string{"stop official"}},
		{"linux private", "private", true, false, false, []string{"stop official", "start private"}},
		{"already official", "official", true, false, false, nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			f := fakeHandoff{states: map[string]unitState{"official": {true, tc.off, true}, "private": {true, tc.priv, true}}, onStop: tc.restart}
			if e := handoff(tc.target, &f); e != nil || !reflect.DeepEqual(tc.ops, f.log) {
				t.Fatalf("%v %v", e, f.log)
			}
		})
	}
	for _, v := range []unitState{{}, {true, false, false}} {
		f := fakeHandoff{states: map[string]unitState{"official": v, "private": {true, true, true}}}
		if !errors.Is(handoff("official", &f), missingCore) || len(f.log) != 0 {
			t.Fatalf("touched existing connection: %v", f.log)
		}
	}
	for _, k := range []string{"official", "private"} {
		orig := map[string]unitState{"official": {true, k == "private", true}, "private": {true, k == "official", true}}
		f := fakeHandoff{states: map[string]unitState{"official": orig["official"], "private": orig["private"]}, checkFail: k}
		if e := handoff(k, &f); !errors.Is(e, switchRestored) || !reflect.DeepEqual(f.states, orig) {
			t.Fatalf("rollback %s %v %v", k, e, f.states)
		}
	}
}

func TestSwitchPreflightAndRecovery(t *testing.T) {
	original := func() map[string]unitState {
		return map[string]unitState{"official": {true, false, true}, "private": {true, true, true}}
	}
	f := fakeHandoff{states: original(), prepareFail: "official"}
	if e := handoff("official", &f); !errors.Is(e, missingCore) || len(f.log) != 0 {
		t.Fatal(e, f.log)
	}
	f = fakeHandoff{states: original(), fail: "stop private"}
	if e := handoff("official", &f); e == nil || len(f.log) != 1 || len(f.checks) != 0 {
		t.Fatal(e, f.log, f.checks)
	}
	f = fakeHandoff{states: original(), checkFail: "official"}
	if e := handoff("official", &f); !errors.Is(e, switchRestored) || !reflect.DeepEqual(f.states, original()) || !reflect.DeepEqual(f.checks, []string{"official", "private"}) {
		t.Fatal(e, f.states, f.checks)
	}
	f = fakeHandoff{states: original(), checkFail: "both"}
	if e := handoff("official", &f); !errors.Is(e, switchRollbackFailed) {
		t.Fatal(e)
	}
	f = fakeHandoff{states: original(), fail: "start official"}
	if e := handoff("official", &f); !errors.Is(e, switchRestored) || !reflect.DeepEqual(f.states, original()) {
		t.Fatal(e, f.states)
	}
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
	if !on && f.states[k].startable {
		return errors.New("stopping a restartable core")
	}
	if !on && f.pending == k {
		return errors.New("old worker has not exited")
	}
	return f.fakeHandoff.change(k, on)
}
func TestExclusiveWindowsHandoff(t *testing.T) {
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
