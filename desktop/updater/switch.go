// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
)

type unitState struct{ present, running, startable bool }
type switchServices interface {
	state(string) (unitState, error)
	prepare(string) error
	change(string, bool) error
	check(string) error
}

// Windows services can be prevented from restarting through SCM recovery,
// boot, or the official tray. Keep the inactive service disabled, not merely
// stopped. Linux has its own systemd ordering rules.
type startupPolicy interface {
	mode(string) (uint32, error)
	setMode(string, uint32) error
	enableMode(string) (uint32, error)
	rememberOfficialMode(uint32) error
	finishPolicy(string) error
}

const (
	modeAutomatic uint32 = 2
	modeManual    uint32 = 3
	modeDisabled  uint32 = 4
)

var missingCore = errors.New("target core service is not installed or is disabled")
var switchRollbackFailed = errors.New("could not restore previous service state")
var switchRestored = errors.New("target not ready; original service state restored")

type servicePair struct{ off, priv unitState }

func inspect(ops switchServices) (servicePair, error) {
	off, e := ops.state("official")
	if e != nil {
		return servicePair{}, e
	}
	priv, e := ops.state("private")
	return servicePair{off, priv}, e
}
func (p servicePair) get(k string) unitState {
	if k == "official" {
		return p.off
	}
	return p.priv
}
func opposite(k string) string {
	if k == "official" {
		return "private"
	}
	return "official"
}
func (p servicePair) selected(target string) bool {
	return p.get(target).running && !p.get(opposite(target)).running
}
func (p servicePair) equalRunning(other servicePair) bool {
	return p.off.running == other.off.running && p.priv.running == other.priv.running
}
func preflight(target string, ops switchServices) (servicePair, error) {
	if target != "private" && target != "official" {
		return servicePair{}, errors.New("unknown backend")
	}
	p, e := inspect(ops)
	if e != nil {
		return p, e
	}
	_, exclusive := ops.(startupPolicy)
	want := p.get(target)
	if !want.present || (!exclusive && !want.running && !want.startable) {
		return p, missingCore
	}
	if e := ops.prepare(target); e != nil {
		return p, e
	}
	other := opposite(target)
	if p.get(other).running {
		if !exclusive && !p.get(other).startable {
			return p, errors.New("source service cannot be restarted")
		}
		if e := ops.prepare(other); e != nil {
			return p, e
		}
	}
	return p, nil
}

// Disable the previous Windows service before stopping it; only after its
// worker has exited may the target be enabled. Never restore two running (or
// two boot-enabled) services, even if the initial system was already conflicted.
func handoff(target string, ops switchServices) error {
	prior, e := preflight(target, ops)
	if e != nil {
		return e
	}
	policy, exclusive := ops.(startupPolicy)
	modes := map[string]uint32{}
	if exclusive {
		for _, k := range []string{"official", "private"} {
			if !prior.get(k).present {
				continue
			}
			if modes[k], e = policy.mode(k); e != nil {
				return e
			}
		}
	}
	other := opposite(target)
	if prior.selected(target) && (!exclusive || (modes[target] != modeDisabled && (!prior.get(other).present || modes[other] == modeDisabled))) {
		return ops.check(target)
	}
	changed := false
	setMode := func(k string, mode uint32) error {
		if !exclusive || !prior.get(k).present {
			return nil
		}
		m, e := policy.mode(k)
		if e != nil {
			return e
		}
		if m == mode {
			return nil
		}
		// Preserve only the policy that existed before this transaction. A
		// failed attempt to enable an independently disabled official service
		// must not create a backup that would re-enable it during uninstall.
		if k == "official" && mode == modeDisabled && modes[k] != modeDisabled {
			if e := policy.rememberOfficialMode(modes[k]); e != nil {
				return e
			}
		}
		e = policy.setMode(k, mode)
		if e == nil {
			changed = true
		}
		return e
	}
	enable := func(k string, mode uint32) error {
		if !exclusive {
			return nil
		}
		if mode == modeDisabled || mode == 0 {
			var e error
			mode, e = policy.enableMode(k)
			if e != nil {
				return e
			}
		}
		return setMode(k, mode)
	}
	stop := func(k string) error {
		st, e := ops.state(k)
		if e != nil {
			return e
		}
		if !st.present {
			return nil
		}

		// The Windows implementation also waits for orphaned daemon processes
		// when the service manager already reports STOPPED.
		if st.running || exclusive {
			e = ops.change(k, false)
			if e == nil && st.running {
				changed = true
			}
			return e
		}
		return nil
	}
	start := func(k string) error {
		st, e := ops.state(k)
		if e != nil {
			return e
		}
		if !st.present || !st.startable {
			return missingCore
		}
		if st.running {
			return nil
		}
		e = ops.change(k, true)
		if e == nil {
			changed = true
		}
		return e
	}
	selectCore := func(k string, mode uint32, run bool) error {
		o := opposite(k)
		if e := setMode(o, modeDisabled); e != nil {
			return e
		}
		if e := stop(o); e != nil {
			return e
		}
		if e := enable(k, mode); e != nil {
			return e
		}
		if run {
			if e := start(k); e != nil {
				return e
			}
			if e := ops.check(k); e != nil {
				return e
			}
		} else if e := stop(k); e != nil {
			return e
		}
		now, e := inspect(ops)
		if e != nil {
			return e
		}
		if now.get(o).running || now.get(k).running != run {
			return errors.New("service state changed during handoff")
		}
		if exclusive {
			if now.get(o).present && now.get(o).startable || !now.get(k).startable {
				return errors.New("service startup policy changed during handoff")
			}
			if e := policy.finishPolicy(k); e != nil {
				return e
			}
		}
		return nil
	}
	restore := func() (bool, error) {
		now, e := inspect(ops)
		if e == nil && now.equalRunning(prior) && !changed {
			if exclusive {
				for k, m := range modes {
					actual, e := policy.mode(k)
					if e != nil || actual != m {
						changed = true
						break
					}
				}
			}
			if !changed {
				return false, nil
			}
		}
		if prior.off.running {
			return true, selectCore("official", modes["official"], true)
		}
		if prior.priv.running {
			return true, selectCore("private", modes["private"], true)
		}
		// Neither service was running. Block any queued restart before stopping
		// either, and do not activate either on rollback.
		if e := setMode(target, modeDisabled); e != nil {
			return false, e
		}
		if e := setMode(other, modeDisabled); e != nil {
			return false, e
		}
		if e := stop(target); e != nil {
			return false, e
		}
		if e := stop(other); e != nil {
			return false, e
		}
		if exclusive {
			// Restore the original selection, or resolve an already unsafe
			// double-auto-start configuration in favor of official.
			k := "private"
			if prior.off.present && modes["official"] != modeDisabled {
				k = "official"
			}
			if (!prior.off.present || modes["official"] == modeDisabled) && (!prior.priv.present || modes["private"] == modeDisabled) {
				if e := setMode("official", modeDisabled); e != nil {
					return false, e
				}
				if e := setMode("private", modeDisabled); e != nil {
					return false, e
				}
				return true, nil
			}
			if prior.get(k).present {
				return true, selectCore(k, modes[k], false)
			}
		}
		return true, nil
	}
	if e := selectCore(target, modes[target], true); e != nil {
		restored, r := restore()
		if r != nil {
			return fmt.Errorf("%w: %v; original failure: %v", switchRollbackFailed, r, e)
		}
		if restored {
			return fmt.Errorf("%w: %v", switchRestored, e)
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
		_, err := preflight(args[1], platformService{root})
		if err != nil {
			if errors.Is(err, missingCore) {
				return 4
			}
			return 5
		}
		return elevateSwitch(root, args[1])
	}
	unlock, e := lockRoot(root, false)
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		return 3
	}
	defer unlock()
	for _, marker := range []string{".core-was-running", ".core-previous"} {
		if _, err := os.Lstat(filepath.Join(root, marker)); !os.IsNotExist(err) {
			return 3
		}
	}
	e = handoff(args[1], platformService{root})
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		if errors.Is(e, switchRollbackFailed) {
			return 6
		}
		if errors.Is(e, switchRestored) {
			return 8
		}
		if errors.Is(e, missingCore) {
			return 4
		}
		return 5
	}
	return 0
}
