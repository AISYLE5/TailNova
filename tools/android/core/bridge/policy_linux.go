// SPDX-License-Identifier: BSD-3-Clause
// The core owns only its tagged policy rules and ts-input exceptions.
package bridge

import (
	"errors"
	"fmt"
	"maps"
	"os"
	"path/filepath"
	"strings"
	"syscall"
)

const moduleDir = "/data/adb/modules/tailnova"

type result struct {
	WiFi   string `json:"wifi,omitempty"`
	OK     bool   `json:"ok"`
	Error  string `json:"error,omitempty"`
	Config string `json:"config"`
	Active int    `json:"active"`
	Total  int    `json:"total"`
}

// Used only by the running core's background reconciliation, never an
// explicit edit/clear or the guard's independent periodic rule reconciliation. The kernel
// rule set is still read for every network notification; the expensive
// firewall subprocess is skipped only if both desired and actual owned rules
// agree with the last fully verified plan.
type policyCache struct {
	valid bool
	want  map[rule]string
}

func (c *policyCache) unchanged(want map[rule]string, have map[rule]bool) bool {
	if c == nil || !c.valid || !maps.Equal(c.want, want) || len(want) != len(have) {
		return false
	}
	for r := range want {
		if !have[r] {
			return false
		}
	}
	return true
}

func reconcile(want map[rule]string) error { return reconcileCached(want, nil) }

func reconcileCached(want map[rule]string, cache *policyCache) error {
	have, err := owned()
	if err != nil {
		if cache != nil {
			cache.valid = false
		}
		return err
	}
	if cache.unchanged(want, have) {
		return nil
	}
	if cache != nil {
		cache.valid = false
	}
	for r := range have {
		if want[r] == "" {
			if err = r.change(false); err != nil && err != syscall.ENOENT {
				return err
			}
		}
	}
	if err = exceptions(want); err != nil {
		return err
	}
	for r := range want {
		if have[r] {
			continue
		}
		if err = r.change(true); err != nil {
			return fmt.Errorf("add %v: %w", r, err)
		}
		// Verify before adding further entries. Some older kernels accept
		// attributes they cannot enforce. Undo that exact request immediately.
		check, err := owned()
		if err != nil || !check[r] {
			return errors.Join(errors.New("kernel did not confirm port rule"), err, r.change(false))
		}
	}
	if cache != nil {
		cache.valid = true
		cache.want = maps.Clone(want)
	}
	return nil
}

func read(path string) (string, error) {
	b, err := os.ReadFile(path)
	if os.IsNotExist(err) {
		return "", nil
	}
	return strings.TrimSpace(string(b)), err
}

func run(dir, names string, args []string) (result, error) {
	return runCached(dir, names, args, nil)
}

func runCached(dir, names string, args []string, cache *policyCache) (result, error) {
	var res result
	if len(args) == 0 || len(args) > 3 || (args[0] == "set") != (len(args) >= 2) {
		return res, errors.New("invalid policy arguments")
	}
	lock, err := os.Open(dir)
	if err != nil {
		return res, err
	}
	defer lock.Close()
	if err = syscall.Flock(int(lock.Fd()), syscall.LOCK_EX); err != nil {
		return res, err
	}
	path := filepath.Join(dir, "bypass.conf")
	old, err := read(path)
	if err != nil {
		return res, err
	}
	res.Config = old
	switch args[0] {
	case "clear":
		return res, reconcile(nil)
	case "set":
		// Compare under the policy lock, before touching kernel state.
		res.Config, err = editConfig(old, args)
		if err != nil {
			return res, err
		}
	case "show", "sync":
	default:
		return res, errors.New("unknown command")
	}
	entries, err := parse(res.Config)
	// Keep manually edited, invalid configurations editable in the UI.
	if args[0] == "show" {
		res.WiFi = wifiSubnet()
		res.Total = len(entries)
		have, readErr := owned()
		res.Active = len(have)
		if err != nil {
			res.Error = err.Error()
		}
		return res, readErr
	}
	if err != nil && args[0] == "sync" {
		return res, errors.Join(err, reconcileCached(nil, cache))
	}
	if err != nil {
		return res, err
	}
	res.Total = len(entries)
	state, err := read(filepath.Join(dir, "run/daemon.wanted"))
	if err != nil {
		return res, err
	}
	if dir == "/data/adb/tailscale" {
		if _, e := os.Stat(moduleDir + "/disable"); e == nil {
			state = "stopped"
		}
	}
	if state == "stopped" {
		entries = nil
	}
	want, err := plan(entries, names)
	if err == nil {
		err = reconcileCached(want, cache)
	}
	if err == nil && args[0] == "set" && res.Config != old {
		// Same filesystem rename, after both kernel operations succeeded.
		if err = os.WriteFile(path+".new", []byte(res.Config), 0600); err == nil {
			err = os.Rename(path+".new", path)
		}
	}
	if err != nil {
		if cache != nil {
			cache.valid = false
		}
		// Rebuild the last saved policy on a failed edit. A failed refresh
		// must not leave rules pointing to a disconnected/reassigned network.
		var restore map[rule]string
		if args[0] == "set" && state != "stopped" {
			if prev, e := parse(old); e == nil {
				restore, _ = plan(prev, names)
			}
		}
		if e := reconcile(restore); e != nil {
			err = errors.Join(err, e, reconcile(nil))
		}
		return res, err
	}
	res.Active = len(want)
	return res, nil
}
