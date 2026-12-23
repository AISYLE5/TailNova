// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"reflect"
	"testing"
)

type fakeHandoff struct {
	states    map[string]unitState
	log       []string
	fail      string
	checkFail bool
	onStop    bool
}

func (f *fakeHandoff) state(k string) (unitState, error) { return f.states[k], nil }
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
	if f.checkFail {
		return errors.New("not ready")
	}
	return nil
}
func TestInteractiveHandoff(t *testing.T) {
	for _, tc := range []struct {
		name, target                string
		off, priv, standby, restart bool
		ops                         []string
	}{
		{"windows to official", "official", false, true, true, false, []string{"stop private", "start official", "start private"}},
		{"linux to official", "official", false, true, false, false, []string{"stop private", "start official"}},
		{"windows to private", "private", true, true, true, false, []string{"stop official"}},
		{"linux automatic resume", "private", true, false, false, true, []string{"stop official"}},
		{"linux private", "private", true, false, false, false, []string{"stop official", "start private"}},
		{"already official", "official", true, false, false, false, nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			f := fakeHandoff{states: map[string]unitState{"official": {true, tc.off, true}, "private": {true, tc.priv, true}}, onStop: tc.restart}
			if e := handoff(tc.target, &f, tc.standby); e != nil || !reflect.DeepEqual(tc.ops, f.log) {
				t.Fatalf("%v %v", e, f.log)
			}
		})
	}
	for _, v := range []unitState{{}, {true, false, false}} {
		f := fakeHandoff{states: map[string]unitState{"official": v, "private": {true, true, true}}}
		if !errors.Is(handoff("official", &f, true), missingCore) || len(f.log) != 0 {
			t.Fatalf("touched existing connection: %v", f.log)
		}
	}
	for _, k := range []string{"official", "private"} {
		orig := map[string]unitState{"official": {true, k == "private", true}, "private": {true, k == "official", true}}
		f := fakeHandoff{states: map[string]unitState{"official": orig["official"], "private": orig["private"]}, checkFail: true}
		if e := handoff(k, &f, false); e == nil || !reflect.DeepEqual(f.states, orig) {
			t.Fatalf("rollback %s %v %v", k, e, f.states)
		}
	}
}
