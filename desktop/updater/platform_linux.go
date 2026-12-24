// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"
)

func installRoot() (string, error) { return "/usr/lib/tailnova", nil }
func validateRoot(root string) error {
	if root != "/usr/lib/tailnova" {
		return errors.New("not an installed TailNova core")
	}
	return nil
}

func lockDpkg(path string) (func(), error) {
	// dpkg uses whole-file POSIX record locks, not flock(2). Never create,
	// unlink or replace its lock: a new inode would not exclude the owner.
	f, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		return nil, err
	}
	lock := syscall.Flock_t{Type: syscall.F_WRLCK, Whence: 0, Start: 0, Len: 0}
	if err = syscall.FcntlFlock(f.Fd(), syscall.F_SETLK, &lock); err != nil {
		f.Close()
		return nil, fmt.Errorf("package manager or another TailNova update is busy: %w", err)
	}
	return func() { f.Close() }, nil
}
func lockRoot(_ string, recovery bool) (func(), error) {
	unlock, err := lockDpkg("/var/lib/dpkg/lock")
	if err != nil {
		return nil, err
	}
	// apt may run unpack and configure as separate dpkg processes. Do not
	// start a new update in between. Explicit recovery is also needed if a
	// preinst/prerm guard refused an interrupted TailNova transaction.
	if !recovery {
		out, e := exec.Command("/usr/bin/dpkg-query", "-W", "-f=${db:Status-Eflag} ${db:Status-Status}", "tailnova").Output()
		if e != nil || string(out) != "ok installed" {
			unlock()
			return nil, errors.New("TailNova package is not fully configured; finish the dpkg operation first")
		}
	}
	return unlock, nil
}

type platformService struct{ root string }

func systemctl(args ...string) (string, error) {
	ctx, c := context.WithTimeout(context.Background(), 60*time.Second)
	defer c()
	out, e := exec.CommandContext(ctx, "/usr/bin/systemctl", args...).CombinedOutput()
	if e != nil {
		return "", fmt.Errorf("TailNova service: %w: %s", e, strings.TrimSpace(string(out)))
	}
	return strings.TrimSpace(string(out)), nil
}
func (s platformService) active() (bool, error) {
	st, e := s.state("private")
	if e != nil {
		return false, e
	}
	if !st.present {
		return false, missingCore
	}
	return st.running, nil
}
func (s platformService) stop() error    { return s.change("private", false) }
func (s platformService) start() error   { return s.change("private", true) }
func (s platformService) healthy() error { return s.check("private") }

func notice(zh bool, s string) {
	exec.Command("/usr/bin/zenity", "--info", "--no-markup", "--title=TailNova", "--width=420", "--text="+s).Run()
}
func question(zh bool, s string) bool {
	return exec.Command("/usr/bin/zenity", "--question", "--no-markup", "--title=TailNova", "--width=420", "--default-cancel", "--text="+s).Run() == nil
}
func applyGUI(root, key string) error {
	c := exec.Command("/usr/bin/pkexec", "--disable-internal-agent", filepath.Join(root, "tailnova-update"), "update", "--confirmed="+key)
	o, e := c.CombinedOutput()
	if e != nil {
		return fmt.Errorf("%w: %s", e, strings.TrimSpace(string(o)))
	}
	return nil
}

func openAppRelease(url string) error { return exec.Command("/usr/bin/gio", "open", url).Run() }

func clientFor(root string, _ []string) (string, error) {
	return filepath.Join(root, "core", files()[0]), nil
}

func elevateSwitch(root, target string) int {
	c := exec.Command("/usr/bin/pkexec", "--disable-internal-agent", filepath.Join(root, "tailnova-update"), "--apply-core", target)
	e := c.Run()
	if e == nil {
		return 0
	}
	var x *exec.ExitError
	if errors.As(e, &x) {
		n := x.ExitCode()
		if n == 126 || n == 127 {
			return 7
		}
		if n >= 2 && n <= 8 {
			return n
		}
	}
	return 5
}
func unitFor(k string) string {
	if k == "official" {
		return "tailscaled.service"
	}
	return "tailnova-core.service"
}
func (s platformService) daemonPath(k string) string {
	if k == "official" {
		return "/usr/sbin/tailscaled"
	}
	return filepath.Join(s.root, "core", "tailscaled")
}

type linuxUnit struct {
	unitState
	startMode   uint32
	pendingMask bool
}

func linuxMode(state string) (uint32, error) {
	switch state {
	case "enabled":
		return modeAutomatic, nil
	case "disabled":
		return modeManual, nil
	case "masked":
		return modeDisabled, nil
	default:
		return 0, fmt.Errorf("unsupported systemd startup policy %q", state)
	}
}
func vendorUnit(name, fragment string) (bool, bool, error) {
	var found, matching bool
	var selected os.FileInfo
	if fragment != "" {
		selected, _ = os.Stat(fragment)
	}
	for _, dir := range []string{"/usr/lib/systemd/system", "/lib/systemd/system"} {
		st, e := os.Stat(filepath.Join(dir, name))
		if os.IsNotExist(e) {
			continue
		}
		if e != nil {
			return false, false, e
		}
		if !st.Mode().IsRegular() {
			return false, false, errors.New("invalid vendor service file")
		}
		found = true
		if selected != nil && os.SameFile(st, selected) {
			matching = true
		}
	}
	return found, matching, nil
}
func persistentMask(name string) bool {
	path := filepath.Join("/etc/systemd/system", name)
	target, e := os.Readlink(path)
	return e == nil && target == "/dev/null"
}

// A stopped unit can be garbage-collected and loaded again from its new mask
// before daemon-reload. It then reports LoadState=masked and still needs the
// reload. A verified cached vendor definition is also safe to stop before
// reloading. Never accept an unverified live service or a transient mask.
func pendingSystemdMask(reload, mask, ownedLoaded, vendorPresent bool, load, active string) bool {
	return reload && mask && (ownedLoaded || vendorPresent && load == "masked" && (active == "inactive" || active == "failed"))
}

func (s platformService) inspectUnit(k string) (linuxUnit, error) {
	if k != "official" && k != "private" {
		return linuxUnit{}, errors.New("unknown backend")
	}
	name := unitFor(k)
	for attempt := 0; attempt < 32; attempt++ {
		v, e := systemctl("show", "-p", "LoadState", "-p", "ActiveState", "-p", "SubState", "-p", "UnitFileState", "-p", "FragmentPath", "-p", "ExecStart", "-p", "NeedDaemonReload", name)
		if e != nil {
			return linuxUnit{}, e
		}
		p := map[string]string{}
		for _, line := range strings.Split(v, "\n") {
			a, b, ok := strings.Cut(line, "=")
			if ok {
				p[a] = b
			}
		}
		load, active := p["LoadState"], p["ActiveState"]
		restartPending := active == "activating" && p["SubState"] == "auto-restart"
		stable := active == "inactive" || active == "failed" || active == "active" || restartPending
		if !stable {
			if active != "activating" && active != "deactivating" && active != "reloading" {
				break
			}
			time.Sleep(250 * time.Millisecond)
			continue
		}
		found, matching, e := vendorUnit(name, p["FragmentPath"])
		if e != nil {
			return linuxUnit{}, e
		}
		if load == "not-found" && !found && active == "inactive" {
			return linuxUnit{}, nil
		}
		// Masking a running unit normally reloads systemd and discards its
		// old ExecStopPost. Keep the loaded vendor config until stop returns.
		// During this transaction UnitFileState can still describe the cached
		// mode even though a persistent /etc mask already exists.
		ownedLoaded := load == "loaded" && matching && strings.Contains(p["ExecStart"], "{ path="+s.daemonPath(k)+" ;")
		if pendingSystemdMask(p["NeedDaemonReload"] == "yes", persistentMask(name), ownedLoaded, found, load, active) {
			return linuxUnit{unitState{true, active == "active" || restartPending, false}, modeDisabled, true}, nil
		}
		mode, e := linuxMode(p["UnitFileState"])
		if e != nil {
			return linuxUnit{}, e
		}
		if p["NeedDaemonReload"] == "yes" {
			return linuxUnit{}, errors.New("systemd unit changed; reload before switching")
		}
		if mode == modeDisabled {
			if load != "masked" || !persistentMask(name) {
				return linuxUnit{}, errors.New("service is not persistently masked")
			}
			if !found && active != "active" && !restartPending {
				return linuxUnit{}, nil
			}
			if !found {
				return linuxUnit{}, errors.New("running service has no verified vendor unit")
			}
		} else if !ownedLoaded {
			return linuxUnit{}, fmt.Errorf("unverified %s service", name)
		}
		return linuxUnit{unitState{true, active == "active" || restartPending, mode != modeDisabled}, mode, false}, nil
	}
	return linuxUnit{}, errors.New("service is changing; refresh and retry")
}
func (s platformService) state(k string) (unitState, error) {
	st, e := s.inspectUnit(k)
	return st.unitState, e
}
func (s platformService) mode(k string) (uint32, error) {
	st, e := s.inspectUnit(k)
	if e != nil {
		return 0, e
	}
	if !st.present {
		return 0, missingCore
	}
	return st.startMode, nil
}
func (s platformService) setMode(k string, mode uint32) error {
	if mode < modeAutomatic || mode > modeDisabled {
		return errors.New("invalid service startup policy")
	}
	oldState, e := s.inspectUnit(k)
	if e != nil {
		return e
	}
	if !oldState.present {
		return missingCore
	}
	old := oldState.startMode
	if old == mode {
		return nil
	}
	name := unitFor(k)
	if mode == modeDisabled {
		// Unlike disable, mask blocks manual, dependency and recovery starts.
		args := []string{"--no-reload", "mask", name}
		if _, e = systemctl(args...); e != nil {
			return e
		}
	} else {
		if old == modeDisabled {
			if _, e = systemctl("unmask", name); e != nil {
				return e
			}
		}
		actual, e := s.mode(k)
		if e != nil {
			return e
		}
		if actual != mode {
			action := "disable"
			if mode == modeAutomatic {
				action = "enable"
			}
			if _, e = systemctl(action, name); e != nil {
				return e
			}
		}
	}
	actual, e := s.mode(k)
	if e != nil {
		return e
	}
	if actual != mode {
		return errors.New("service startup policy changed externally")
	}
	return nil
}
func daemonExists(image string) (bool, error) {
	if resolved, e := filepath.EvalSymlinks(image); e == nil {
		image = resolved
	}
	entries, e := os.ReadDir("/proc")
	if e != nil {
		return false, e
	}
	for _, entry := range entries {
		if _, e := strconv.Atoi(entry.Name()); e != nil {
			continue
		}
		dir := filepath.Join("/proc", entry.Name())
		comm, e := os.ReadFile(filepath.Join(dir, "comm"))
		if e != nil {
			continue
		}
		if strings.TrimSpace(string(comm)) != "tailscaled" {
			continue
		}
		v, e := os.Readlink(filepath.Join(dir, "exe"))
		if os.IsNotExist(e) {
			continue
		}
		if e != nil {
			return false, e
		}
		if strings.TrimSuffix(v, " (deleted)") == image {
			return true, nil
		}
	}
	return false, nil
}
func waitDaemonExit(image string) error {
	until := time.Now().Add(15 * time.Second)
	for {
		live, e := daemonExists(image)
		if e != nil {
			return e
		}
		if !live {
			return nil
		}
		if time.Now().After(until) {
			return fmt.Errorf("previous daemon still running: %s", image)
		}
		time.Sleep(150 * time.Millisecond)
	}
}
func (s platformService) change(k string, on bool) error {
	if on {
		other := opposite(k)
		st, e := s.inspectUnit(other)
		if e != nil {
			return e
		}
		if st.running || st.pendingMask || st.present && st.startable {
			return errors.New("other core is not masked")
		}
		if e := waitDaemonExit(s.daemonPath(other)); e != nil {
			return e
		}
		current, e := s.state(k)
		if e != nil {
			return e
		}
		if !current.present || !current.startable {
			return missingCore
		}
		if _, e := systemctl("start", unitFor(k)); e != nil {
			return e
		}
		current, e = s.state(k)
		if e != nil {
			return e
		}
		if !current.running {
			return errors.New("target core did not start")
		}
		return nil
	}
	st, e := s.inspectUnit(k)
	if e != nil {
		return e
	}
	if st.present {
		if _, e := systemctl("stop", unitFor(k)); e != nil {
			return e
		}
		if st.pendingMask {
			if _, e := systemctl("daemon-reload"); e != nil {
				return e
			}
		}
		st, e = s.inspectUnit(k)
		if e != nil {
			return e
		}
		if st.running || st.pendingMask {
			return errors.New("old core did not stop")
		}
	}
	return waitDaemonExit(s.daemonPath(k))
}
func (s platformService) prepare(k string) error {
	if k == "official" {
		return prepareDaemon(s.root, k, "/usr/bin/tailscale", s.daemonPath(k))
	}
	return prepareDaemon(s.root, k, filepath.Join(s.root, "core", "tailscale"), filepath.Join(s.root, "core", "tailscaled"))
}
func (s platformService) check(k string) error {
	check := func() error {
		off, e := s.inspectUnit("official")
		if e != nil {
			return e
		}
		priv, e := s.inspectUnit("private")
		if e != nil {
			return e
		}
		if off.pendingMask || priv.pendingMask || k == "official" && (!off.running || !off.startable || priv.running || priv.present && priv.startable) || k == "private" && (!priv.running || !priv.startable || off.running || off.present && off.startable) {
			return errors.New("active core changed during handoff")
		}
		return nil
	}
	if e := check(); e != nil {
		return e
	}
	if k == "official" {
		if e := officialHealth("/usr/bin/tailscale", check); e != nil {
			return e
		}
	} else if e := privateHealth(s.root, check); e != nil {
		return e
	}
	return check()
}

func packageServiceCLI(root string, args []string) int {
	if len(args) != 2 || os.Geteuid() != 0 || validateRoot(root) != nil {
		return 2
	}
	exe, e := os.Executable()
	if e != nil || exe != filepath.Join(root, "tailnova-update") {
		return 2
	}
	service := platformService{root}
	if e := service.packageService(args[1]); e != nil {
		fmt.Fprintln(os.Stderr, e)
		return 1
	}
	return 0
}

// systemctl disable deliberately ignores a masked vendor unit, even when its
// own WantedBy symlink remains. Remove just TailNova's one verified boot link
// while the service stays masked; never unmask it to clean up an installation.
func removePrivateEnablement() error {
	link := "/etc/systemd/system/multi-user.target.wants/tailnova-core.service"
	target, e := os.Readlink(link)
	if os.IsNotExist(e) {
		return nil
	}
	if e != nil {
		return e
	}
	if !filepath.IsAbs(target) {
		target = filepath.Join(filepath.Dir(link), target)
	}
	found, matching, e := vendorUnit(unitFor("private"), filepath.Clean(target))
	if e != nil {
		return e
	}
	if !found || !matching {
		return errors.New("unverified TailNova boot link")
	}
	if e := os.Remove(link); e != nil {
		return e
	}
	_, e = systemctl("daemon-reload")
	return e
}
func (s platformService) packageService(action string) error {
	switch action {
	case "configure-fresh", "configure-upgrade":
		if _, e := systemctl("daemon-reload"); e != nil {
			return e
		}
		p, e := inspect(s)
		if e != nil {
			return e
		}
		fresh := action == "configure-fresh"
		// Preserve a running backend on upgrade. For a fresh install, an
		// installed unmasked official service is preferred without starting it.
		if p.off.running || p.off.present && p.off.startable && !p.priv.running {
			return handoffTo("official", s, p.off.running, false, 0)
		}
		if !fresh && !p.priv.running && !p.priv.startable && !p.off.startable {
			return nil // both deliberately blocked
		}
		mode := uint32(0)
		if fresh {
			mode = modeAutomatic
		}
		return handoffTo("private", s, fresh || p.priv.running, p.priv.running, mode)
	case "remove":
		p, e := inspect(s)
		if e != nil {
			return e
		}
		if p.priv.present {
			if e := s.setMode("private", modeDisabled); e != nil {
				return e
			}
			if e := s.change("private", false); e != nil {
				return e
			}
			if e := removePrivateEnablement(); e != nil {
				return e
			}
		}
		m, e := s.originalOfficialMode()
		if e != nil {
			return e
		}
		if m != 0 && p.off.present && !p.off.startable {
			if e := s.setMode("official", m); e != nil {
				return e
			}
		}
		return s.finishPolicy("official")
	default:
		return errors.New("unknown package service operation")
	}
}
