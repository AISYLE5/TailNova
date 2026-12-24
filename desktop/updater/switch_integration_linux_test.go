// SPDX-License-Identifier: BSD-3-Clause
// Optional systemd integration. Only creates user units running sleep; it never
// names, starts or stops a Tailscale/TailNova service or opens a network socket.
package main

import (
	"fmt"
	"os"
	"os/exec"
	"strings"
	"testing"
	"time"
)

type fixtureUnits struct {
	prefix    string
	failCheck string
}

func (u fixtureUnits) name(k string) string {
	if k != "official" && k != "private" {
		panic("unexpected fixture")
	}
	return u.prefix + k + ".service"
}
func (u fixtureUnits) state(k string) (unitState, error) {
	b, e := exec.Command("/usr/bin/systemctl", "--user", "show", "-p", "ActiveState", "--value", u.name(k)).CombinedOutput()
	if e != nil {
		return unitState{}, fmt.Errorf("probe fixture: %v: %s", e, b)
	}
	switch strings.TrimSpace(string(b)) {
	case "active":
		return unitState{true, true, true}, nil
	case "inactive":
		return unitState{true, false, true}, nil
	}
	return unitState{}, fmt.Errorf("unexpected fixture unit state %s", b)
}
func (u fixtureUnits) change(k string, on bool) error {
	n := u.name(k)
	var c *exec.Cmd
	if on {
		c = exec.Command("/usr/bin/systemd-run", "--user", "--quiet", "--collect", "--property=Type=exec", "--unit", n, "--", "/usr/bin/sleep", "120")
	} else {
		c = exec.Command("/usr/bin/systemctl", "--user", "stop", n)
	}
	b, e := c.CombinedOutput()
	if e != nil {
		return fmt.Errorf("fixture operation: %w: %s", e, b)
	}
	return nil
}
func (u fixtureUnits) prepare(string) error { return nil }
func (u fixtureUnits) check(k string) error {
	if u.failCheck == k {
		return fmt.Errorf("simulated readiness failure")
	}
	s, e := u.state(k)
	if e != nil {
		return e
	}
	if !s.running {
		return fmt.Errorf("fixture not running")
	}
	return nil
}
func TestSystemdUserHandoff(t *testing.T) {
	if os.Getenv("TN_TEST_SWITCH_USER_UNITS") != "1" {
		t.Skip("isolated user-unit integration is opt-in")
	}
	u := fixtureUnits{prefix: fmt.Sprintf("tn-test-%d-%d-", os.Getpid(), time.Now().UnixNano())}
	t.Cleanup(func() {
		for _, k := range []string{"private", "official"} {
			if s, e := u.state(k); e == nil && s.running {
				if e = u.change(k, false); e != nil {
					t.Error(e)
				}
			}
		}
	})
	if e := u.change("private", true); e != nil {
		t.Fatal(e)
	}
	verify := func(on string) {
		t.Helper()
		for _, k := range []string{"private", "official"} {
			s, e := u.state(k)
			if e != nil || s.running != (k == on) {
				t.Fatalf("fixture %s: %v %v", k, s, e)
			}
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
}
