// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"os"
	"runtime"
)

type unitState struct{ present, running, startable bool }
type switchServices interface {
	state(string) (unitState, error)
	change(string, bool) error
	check(string) error
}

var missingCore = errors.New("target core service is not installed or is disabled")
var switchRollbackFailed = errors.New("could not restore previous service state")

// This only hands off running services. It never changes startup policy, node files,
// account login or operator permissions. Both probes precede the first mutation.
func handoff(target string, ops switchServices, supervisor bool) error {
	if target != "private" && target != "official" {
		return errors.New("unknown backend")
	}
	off, e := ops.state("official")
	if e != nil {
		return e
	}
	priv, e := ops.state("private")
	if e != nil {
		return e
	}
	want := priv
	if target == "official" {
		want = off
	}
	if !want.present || (!want.running && !want.startable) {
		return missingCore
	}
	if target == "official" && off.running {
		return ops.check(target)
	}
	if target == "private" && !off.running && priv.running {
		return ops.check(target)
	}
	// Do not stop a running disabled service: rollback could not restart it.
	if (off.running && !off.startable) || (priv.running && !priv.startable) {
		return errors.New("source service cannot be restarted")
	}
	set := func(k string, on bool) error {
		st, e := ops.state(k)
		if e != nil {
			return e
		}
		if st.running == on {
			return nil
		}
		if !st.present || (on && !st.startable) {
			return missingCore
		}
		return ops.change(k, on)
	}
	restore := func() error {
		// A permission failure before the first change must not bounce either service.
		nowOff, eo := ops.state("official")
		nowPrivate, ep := ops.state("private")
		if eo == nil && ep == nil && nowOff.running == off.running && nowPrivate.running == priv.running {
			return nil
		}
		if off.running {
			if e := set("private", false); e != nil {
				return e
			}
			if e := set("official", true); e != nil {
				return e
			}
			if supervisor && priv.running {
				return set("private", true)
			}
			return nil
		}
		if e := set("official", false); e != nil {
			return e
		}
		return set("private", priv.running)
	}
	apply := func() error {
		other := "official"
		if target == "official" {
			other = "private"
		}
		if e := set(other, false); e != nil {
			return e
		}
		if e := set(target, true); e != nil {
			return e
		}
		if e := ops.check(target); e != nil {
			return e
		}
		// Windows keeps a passive supervisor ready after the official core starts.
		if supervisor && target == "official" && priv.running {
			return set("private", true)
		}
		return nil
	}
	if e := apply(); e != nil {
		if r := restore(); r != nil {
			return fmt.Errorf("%w: %v; original failure: %v", switchRollbackFailed, r, e)
		}
		return e
	}
	return nil
}
func switchCLI(root string, args []string) int {
	if len(args) != 2 || (args[1] != "private" && args[1] != "official") {
		return 2
	}
	if e := validateRoot(root); e != nil {
		return 3
	}
	if args[0] == "--switch-core" {
		st, err := (platformService{root}).state(args[1])
		if err != nil {
			return 5
		}
		if !st.present || (!st.startable && !st.running) {
			return 4
		}
		return elevateSwitch(root, args[1])
	}
	unlock, e := lockRoot(root, false)
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		return 3
	}
	defer unlock()
	e = handoff(args[1], platformService{root}, runtime.GOOS == "windows")
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		if errors.Is(e, switchRollbackFailed) {
			return 6
		}
		if errors.Is(e, missingCore) {
			return 4
		}
		return 5
	}
	return 0
}
