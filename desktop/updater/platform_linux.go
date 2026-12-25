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
	st, e := s.state()
	if e != nil {
		return false, e
	}
	if !st.present {
		return false, missingCore
	}
	return st.running, nil
}
func (s platformService) stop() error    { return s.change(false) }
func (s platformService) start() error   { return s.change(true) }
func (s platformService) healthy() error { return s.check() }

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

const coreUnit = "tailnova-core.service"

func (s platformService) daemonPath() string {
	return filepath.Join(s.root, "core", "tailscaled")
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
func (s platformService) inspectUnit() (unitState, error) {
	name := coreUnit
	for attempt := 0; attempt < 32; attempt++ {
		v, e := systemctl("show", "-p", "LoadState", "-p", "ActiveState", "-p", "SubState", "-p", "UnitFileState", "-p", "FragmentPath", "-p", "ExecStart", "-p", "NeedDaemonReload", name)
		if e != nil {
			return unitState{}, e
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
			return unitState{}, e
		}
		if load == "not-found" && !found && active == "inactive" {
			return unitState{}, nil
		}
		ownedLoaded := load == "loaded" && matching && strings.Contains(p["ExecStart"], "{ path="+s.daemonPath()+" ;")
		if p["NeedDaemonReload"] == "yes" {
			return unitState{}, errors.New("systemd unit changed; reload before updating")
		}
		running := active == "active" || restartPending
		if load == "masked" && !running {
			return unitState{found, false, false}, nil
		}
		if !ownedLoaded {
			return unitState{}, fmt.Errorf("unverified %s service", name)
		}
		policy := p["UnitFileState"]
		return unitState{true, running, policy != "masked" && policy != "masked-runtime"}, nil
	}
	return unitState{}, errors.New("service is changing; refresh and retry")
}
func (s platformService) state() (unitState, error) {
	return s.inspectUnit()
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
func (s platformService) change(on bool) error {
	if on {
		current, e := s.state()
		if e != nil {
			return e
		}
		if !current.present || !current.startable {
			return missingCore
		}
		if _, e := systemctl("start", coreUnit); e != nil {
			return e
		}
		current, e = s.state()
		if e != nil {
			return e
		}
		if !current.running {
			return errors.New("TailNova core did not start")
		}
		return nil
	}
	st, e := s.inspectUnit()
	if e != nil {
		return e
	}
	if st.present {
		if _, e := systemctl("stop", coreUnit); e != nil {
			return e
		}
		st, e = s.inspectUnit()
		if e != nil {
			return e
		}
		if st.running {
			return errors.New("TailNova core did not stop")
		}
	}
	return waitDaemonExit(s.daemonPath())
}
func (s platformService) check() error {
	check := func() error {
		st, e := s.state()
		if e != nil {
			return e
		}
		if !st.running {
			return errors.New("TailNova core is not running")
		}
		return nil
	}
	if e := check(); e != nil {
		return e
	}
	if e := privateHealth(s.root, check); e != nil {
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

// Read-only conflict reporting; never alter official Tailscale.
func warnOfficialConflict() {
	out, e := systemctl("show", "-p", "ActiveState", "-p", "UnitFileState", "tailscaled.service")
	if e != nil {
		return
	}
	if strings.Contains(out, "ActiveState=active") || strings.Contains(out, "ActiveState=activating") ||
		strings.Contains(out, "ActiveState=deactivating") || strings.Contains(out, "ActiveState=reloading") ||
		strings.Contains(out, "UnitFileState=enabled") {
		fmt.Fprintln(os.Stderr, "WARNING: Official Tailscale service conflict detected. Resolve it manually. / 警告：检测到官方 Tailscale 服务冲突，请自行处理。")
	}
}

func (s platformService) packageService(action string) error {
	switch action {
	case "configure-fresh", "configure-upgrade":
		if _, e := systemctl("daemon-reload"); e != nil {
			return e
		}
		warnOfficialConflict()
		st, e := s.inspectUnit()
		if e != nil {
			return e
		}
		if !st.present {
			return missingCore
		}
		if action == "configure-fresh" {
			if _, e := systemctl("enable", coreUnit); e != nil {
				return e
			}
			if e := s.start(); e != nil {
				return e
			}
			return s.healthy()
		}
		if st.running {
			fmt.Fprintln(os.Stderr, "TailNova: restart the bundled service manually when convenient to load the upgraded core. / TailNova：升级后请在方便时自行重启自带服务以加载新内核。")
		}
		return nil
	case "remove":
		st, e := s.inspectUnit()
		if e != nil {
			return e
		}
		if !st.present {
			return nil
		}
		if st.running {
			return errors.New("stop tailnova-core.service manually before removing TailNova")
		}
		_, e = systemctl("disable", coreUnit)
		return e
	default:
		return errors.New("unknown package service operation")
	}
}
