// SPDX-License-Identifier: BSD-3-Clause
// The core owns only its tagged policy rules and ts-input exceptions.
package bridge

import (
	"crypto/sha256"
	"errors"
	"fmt"
	"maps"
	"net/netip"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"syscall"
	"unicode"
)

const moduleDir = "/data/adb/modules/tailnova"

type result struct {
	Scope      string     `json:"scope"`
	Session    string     `json:"session"`
	Revision   string     `json:"revision"`
	Generation uint64     `json:"generation"`
	ReadOnly   bool       `json:"readOnly"`
	Links      []linkInfo `json:"links,omitempty"`
	States     []string   `json:"states"`
	OK         bool       `json:"ok"`
	Error      string     `json:"error,omitempty"`
	Config     string     `json:"config"`
	Active     int        `json:"active"`
	Total      int        `json:"total"`
}

// Used only by the running core's background reconciliation, never an
// explicit edit/clear or the guard's independent periodic rule reconciliation. The kernel
// rule set is still read for every network notification; the expensive
// firewall subprocess is skipped only if both desired and actual owned rules
// agree with the last fully verified plan.
type policyCache struct {
	valid bool
	want  map[rule]string
	env   policyEnvironment
}

// A control-plane peer update does not require scanning the kernel if
// neither the selected profile nor the protected-route/activation plan changed.
func samePolicyEnvironment(a, b policyEnvironment) bool {
	if a.Session != b.Session || a.Profile != b.Profile || a.Live != b.Live || a.Running != b.Running || a.Exit != b.Exit || a.Managed != b.Managed {
		return false
	}
	if slices.Equal(a.Protected, b.Protected) {
		return true
	}
	// Treat ordering and duplicate route notifications as irrelevant.
	set := map[netip.Prefix]bool{}
	for _, p := range a.Protected {
		set[p] = true
	}
	other := map[netip.Prefix]bool{}
	for _, p := range b.Protected {
		other[p] = true
	}
	return maps.Equal(set, other)
}
func (c *policyCache) sameEnvironment(env policyEnvironment) bool {
	return c != nil && c.valid && samePolicyEnvironment(c.env, env)
}
func (c *policyCache) saveEnvironment(env policyEnvironment) {
	env.Current = nil
	env.Commit = nil
	env.Protected = slices.Clone(env.Protected)
	c.env = env
}

const lastBypassProfile = "bypass-profile"

func validProfileScope(profile string) bool {
	return profile != "" && len(profile) <= 128 && strings.IndexFunc(profile, func(r rune) bool { return unicode.IsSpace(r) || unicode.IsControl(r) }) < 0
}
func scopedPolicyPath(dir, profile string) string {
	return filepath.Join(dir, "bypass-"+fmt.Sprintf("%x", sha256.Sum256([]byte(profile)))+".json")
}

// Never fall back to an older profile when the live backend has no persisted
// selected profile. Offline editing is allowed only for the explicit last ID.
func policyScope(dir string, env policyEnvironment) (string, error) {
	marker := filepath.Join(dir, lastBypassProfile)
	if !env.Live {
		old, err := read(marker)
		if err != nil {
			return "", err
		}
		if validProfileScope(old) {
			return old, nil
		}
		return "", nil
	}
	scope := env.Profile
	if !validProfileScope(scope) {
		scope = ""
	}
	// This marker is only an offline read-only display hint, never live
	// configuration ownership. Failure to save the hint cannot change policy.
	old, _ := read(marker)
	if old != scope {
		_ = writeAtomic(marker, scope, true)
	}
	return scope, nil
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
	have, foreign, err := ownedAndForeign()
	if err != nil {
		if cache != nil {
			cache.valid = false
		}
		return err
	}
	for r := range want {
		if foreign[r.slot()] {
			return fmt.Errorf("policy priority %d already in use", r.Priority)
		}
	}
	if cache.unchanged(want, have) {
		for r := range want {
			if r.Dst.Overlaps(cgnat) {
				return exceptions(want)
			}
		}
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

func runWithEnvironment(dir, names string, args []string, cache *policyCache, env policyEnvironment) (result, error) {
	var res result
	if len(args) == 0 || (args[0] == "set" && len(args) != 5) || (args[0] != "set" && len(args) != 1) {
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
	if args[0] == "clear" {
		return res, reconcile(nil)
	}
	if env.Current != nil {
		current, commit := env.Current, env.Commit
		env = current()
		env.Current = current
		env.Commit = commit
	}
	if !env.Live && args[0] == "set" || env.Live && args[0] == "show" {
		return res, errors.New("invalid bypass command for this core state")
	}
	scope, err := policyScope(dir, env)
	if err != nil {
		if cache != nil {
			cache.valid = false
		}
		return res, err
	}
	res.Scope = scope
	res.Session = env.Session
	res.ReadOnly = !env.Live
	if scope == "" {
		if args[0] == "set" {
			return res, errors.New("bypass profile changed")
		}
		if args[0] == "sync" {
			err = reconcileCached(nil, cache)
			if err == nil && cache != nil {
				cache.saveEnvironment(env)
			}
			return res, err
		}
		res.States = []string{}
		return res, nil
	}
	if args[0] == "set" && (args[3] != scope || args[4] != env.Session || !validPolicySession(env.Session)) {
		return res, errors.New("bypass profile changed")
	}
	path := scopedPolicyPath(dir, scope)
	old, err := read(path)
	if err != nil {
		if args[0] == "sync" {
			return res, errors.Join(err, reconcileCached(nil, cache))
		}
		return res, err
	}
	res.Config = old
	var rules []RuleSpec
	var entries []entry
	switch args[0] {
	case "set":
		rules, entries, err = editConfig(old, args[1], args[2])
		if err != nil {
			res.Config = ""
			return res, err
		}
		res.Config = ConfigJSON(rules)
	case "show", "sync":
		rules, entries, err = parseRules(old, "android")
	default:
		return res, errors.New("unknown command")
	}
	if err != nil {
		if args[0] == "show" {
			res.Error = err.Error()
			return res, nil
		}
		if args[0] == "sync" {
			return res, errors.Join(err, reconcileCached(nil, cache))
		}
		return res, err
	}
	res.Total = len(rules)
	res.States = make([]string, len(rules))
	for i, r := range rules {
		if r.Enabled {
			res.States[i] = "unknown"
		} else {
			res.States[i] = "off"
		}
	}
	res.Revision = fmt.Sprintf("%x", sha256.Sum256([]byte(res.Config)))
	if !env.Live && args[0] == "show" {
		for i, r := range rules {
			if r.Enabled {
				res.States[i] = "stopped"
			}
		}
		return res, nil
	}
	report := &res
	state, err := read(filepath.Join(dir, "run/daemon.wanted"))
	if err != nil {
		if args[0] == "sync" {
			return res, errors.Join(err, reconcileCached(nil, cache))
		}
		return res, err
	}
	if dir == "/data/adb/tailscale" {
		if _, e := os.Stat(moduleDir + "/disable"); e == nil {
			state = "stopped"
		}
	}
	authoritative := env
	if state == "stopped" {
		env.Running = false
	}
	want, err := planState(entries, names, report, env)
	stale := func() bool { return env.Current != nil && !samePolicyEnvironment(authoritative, env.Current()) }
	if stale() {
		if cache != nil {
			cache.valid = false
		}
		return res, errors.Join(errors.New("bypass profile or policy changed"), reconcile(nil))
	}
	if err == nil {
		err = reconcileCached(want, cache)
	}
	if err == nil && stale() {
		err = errors.New("bypass profile or policy changed")
	}
	committed := false
	if err == nil && args[0] == "set" && res.Config != old {
		write := func() error { return writeAtomic(path, res.Config, true) }
		if env.Commit != nil {
			err = env.Commit(scope, env.Session, write)
		} else {
			err = write()
		}
		committed = err == nil
	}
	if err == nil && stale() {
		if committed {
			// The edit was committed under the selected session's lock.
			// Never restore old rules after the profile changed; the caller
			// acknowledges the saved old profile and syncs the current one.
			if cache != nil {
				cache.valid = false
			}
			for i, state := range res.States {
				if state == "active" {
					res.States[i] = "unknown"
				}
			}
			return res, reconcile(nil)
		}
		err = errors.New("bypass profile or policy changed")
	}
	if err != nil {
		if cache != nil {
			cache.valid = false
		}
		var restore map[rule]string
		if args[0] == "set" && env.Running && !stale() {
			if _, prev, e := parseRules(old, "android"); e == nil {
				restore, _ = planState(prev, names, nil, env)
			}
		}
		if e := reconcile(restore); e != nil {
			err = errors.Join(err, e, reconcile(nil))
		}
		return res, err
	}
	if cache != nil {
		cache.saveEnvironment(authoritative)
	}
	for _, s := range res.States {
		if s == "active" {
			res.Active++
		}
	}
	return res, nil
}
