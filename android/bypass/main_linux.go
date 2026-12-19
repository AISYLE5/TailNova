// SPDX-License-Identifier: BSD-3-Clause
// ts-bypass owns only its tagged policy rules and ts-input exceptions.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"syscall"
)

type result struct {
	WiFi   string `json:"wifi,omitempty"`
	OK     bool   `json:"ok"`
	Error  string `json:"error,omitempty"`
	Config string `json:"config"`
	Active int    `json:"active"`
	Total  int    `json:"total"`
}

func reconcile(want map[rule]string) error {
	have, err := owned()
	if err != nil {
		return err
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
	var res result
	if len(args) == 0 || len(args) > 3 || (args[0] == "set") != (len(args) >= 2) {
		return res, errors.New("usage: ts-bypass show | set TEXT [EXPECTED] | sync | clear")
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
		return res, errors.Join(err, reconcile(nil))
	}
	if err != nil {
		return res, err
	}
	res.Total = len(entries)
	state, err := read(filepath.Join(dir, "run/daemon.wanted"))
	if err != nil {
		return res, err
	}
	module, err := read(filepath.Join(dir, "module-dir"))
	if err != nil {
		return res, err
	}
	if module != "" {
		if _, err = os.Stat(filepath.Join(module, "disable")); err == nil {
			state = "stopped"
		}
	}
	if state == "stopped" {
		entries = nil
	}
	want, err := plan(entries, names)
	if err == nil {
		err = reconcile(want)
	}
	if err == nil && args[0] == "set" && res.Config != old {
		// Same filesystem rename, after both kernel operations succeeded.
		if err = os.WriteFile(path+".new", []byte(res.Config), 0600); err == nil {
			err = os.Rename(path+".new", path)
		}
	}
	if err != nil {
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

func main() {
	exe, err := os.Executable()
	var res result
	if err == nil {
		res, err = run(filepath.Dir(filepath.Dir(exe)), "/data/misc/net/rt_tables", os.Args[1:])
	}
	res.OK = err == nil
	if err != nil {
		res.Config = ""
		res.Error = err.Error()
	}
	json.NewEncoder(os.Stdout).Encode(res)
	if err != nil {
		os.Exit(1)
	}
}
