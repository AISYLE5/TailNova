// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"errors"
	"fmt"
	"io"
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
func (s platformService) start() error   { return s.operations().start(os.Stderr) }
func (s platformService) healthy() error { return s.operations().check(os.Stderr) }
func (s platformService) stop() error    { return s.operations().stop() }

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
func daemonExists(image, procRoot string) (bool, error) {
	if resolved, e := filepath.EvalSymlinks(image); e == nil {
		image = resolved
	}
	entries, e := os.ReadDir(procRoot)
	if e != nil {
		return false, e
	}
	for _, entry := range entries {
		if _, e := strconv.Atoi(entry.Name()); e != nil {
			continue
		}
		dir := filepath.Join(procRoot, entry.Name())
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
func waitDaemonExit(image, procRoot string) error {
	until := time.Now().Add(15 * time.Second)
	for {
		live, e := daemonExists(image, procRoot)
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

// Keep startup and health checks identical for the updater and package
// configuration; only the destination for non-fatal diagnostics differs.
type linuxServiceOperations struct {
	restartMarker string
	command       func(...string) (string, error)
	state         func() (unitState, error)
	waitExit      func() error
	health        func(func() error) error
}

func (s platformService) operations() linuxServiceOperations {
	return linuxServiceOperations{
		restartMarker: "/var/lib/tailnova-core/.restart-after-upgrade",
		command:       systemctl,
		state:         s.state,
		waitExit:      func() error { return waitDaemonExit(s.daemonPath(), "/proc") },
		health:        func(check func() error) error { return privateHealth(s.root, check) },
	}
}

func (s linuxServiceOperations) conflictStopped() error {
	if err := s.waitExit(); err != nil {
		return err
	}
	return fmt.Errorf("%w: resolve the official service conflict, then start TailNova manually / 请解决官方服务冲突后手动启动 TailNova", errCoreConflict)
}

func (s linuxServiceOperations) start(out io.Writer) error {
	current, e := s.state()
	if e != nil {
		return e
	}
	if !current.present || !current.startable {
		return missingCore
	}
	if !current.running && warnOfficialConflict(s.command, out) {
		return s.conflictStopped()
	}
	_, startErr := s.command("start", coreUnit)
	current, e = s.state()
	if e != nil {
		return e
	}
	if !current.running && coreConflictStopped(s.command, out) {
		return s.conflictStopped()
	}
	if startErr != nil {
		return startErr
	}
	if !current.running {
		return errors.New("TailNova core did not start")
	}
	return nil
}

func (s linuxServiceOperations) stop() error {
	st, e := s.state()
	if e != nil {
		return e
	}
	if st.present {
		if _, e := s.command("stop", coreUnit); e != nil {
			return e
		}
		st, e = s.state()
		if e != nil {
			return e
		}
		if st.running {
			return errors.New("TailNova core did not stop")
		}
	}
	return s.waitExit()
}
func (s linuxServiceOperations) check(out io.Writer) error {
	check := func() error {
		st, e := s.state()
		if e != nil {
			return e
		}
		if !st.running {
			if coreConflictStopped(s.command, out) {
				return s.conflictStopped()
			}
			return errors.New("TailNova core is not running")
		}
		return nil
	}
	if e := check(); e != nil {
		return e
	}
	if e := s.health(check); e != nil {
		if stateErr := check(); errors.Is(stateErr, errCoreConflict) {
			return stateErr
		}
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

// ActiveState is an observed unit state, not UnitFileState/startup policy.
// Compare one complete systemctl value rather than searching for prefixes.
func officialConflictState(active string) bool {
	switch active {
	case "active", "activating", "deactivating", "reloading", "refreshing", "maintenance":
		return true
	default:
		return false
	}
}

// Read-only conflict reporting; never alter either service's state or policy.
// The package path discards diagnostics; the updater retains manual advice.
// Inject the read-only query/output in tests so an actual systemd is not needed.
func warnOfficialConflict(query func(...string) (string, error), out io.Writer) bool {
	active, e := query("show", "--property=ActiveState", "--value", "tailscaled.service")
	if e != nil || !officialConflictState(active) {
		return false
	}
	fmt.Fprintln(out, "WARNING: The official Tailscale service is not fully stopped; TailNova will remain stopped. / 警告：官方 Tailscale 服务尚未完全停止，TailNova 将保持停止。")
	fmt.Fprintln(out, "Stop the official service manually, then start TailNova manually: / 请手动停止官方服务，然后手动启动 TailNova：")
	fmt.Fprintln(out, "sudo systemctl stop tailscaled.service")
	fmt.Fprintln(out, "sudo systemctl start tailnova-core.service")
	return true
}

// The core exits 78 after an observed conflict, and its sole ExecCondition
// skips the start when admission is blocked. Read the latched result so an
// official service that quickly stops cannot trigger an automatic retry.
func coreConflictStopped(query func(...string) (string, error), out io.Writer) bool {
	if warnOfficialConflict(query, out) {
		return true
	}
	value, err := query("show", "-p", "Result", "-p", "ExecMainStatus", coreUnit)
	if err != nil {
		return false
	}
	for _, line := range strings.Split(value, "\n") {
		if line == "Result=exec-condition" || line == "ExecMainStatus=78" {
			fmt.Fprintln(out, "TailNova startup blocked by service conflict safety; start TailNova manually after resolving the conflict. / TailNova 因服务冲突保护未启动，请解决冲突后手动启动。")
			return true
		}
	}
	return false
}

func (s platformService) packageService(action string) error {
	return s.operations().packageService(action)
}

func (s linuxServiceOperations) clearRestartMarker() error {
	err := os.Remove(s.restartMarker)
	if os.IsNotExist(err) {
		return nil
	}
	return err
}

func (s linuxServiceOperations) packageService(action string) error {
	switch action {
	case "configure-fresh", "configure-upgrade":
		if _, e := s.command("daemon-reload"); e != nil {
			return e
		}
		st, e := s.state()
		if e != nil {
			return e
		}
		if !st.present {
			return missingCore
		}
		if action == "configure-fresh" {
			if _, e := s.command("enable", coreUnit); e != nil {
				return e
			}
		} else {
			// dpkg can repeat configure after any failure. Remember the running
			// state before stopping, even across reboots and interrupted starts.
			if st.running {
				if !st.startable {
					return missingCore
				}
				if err := os.Mkdir(s.restartMarker, 0700); err != nil && !os.IsExist(err) {
					return err
				}
				if err := s.stop(); err != nil {
					return err
				}
			} else {
				if err := s.waitExit(); err != nil {
					return err
				}
				info, err := os.Lstat(s.restartMarker)
				if os.IsNotExist(err) {
					return nil // originally stopped
				}
				if err != nil {
					return err
				}
				if !info.IsDir() {
					return errors.New("invalid upgrade restart marker")
				}
			}
		}
		if e = s.start(io.Discard); e == nil {
			e = s.check(io.Discard)
		}
		if e != nil && !errors.Is(e, errCoreConflict) {
			return e
		}
		return s.clearRestartMarker()
	case "remove":
		st, e := s.state()
		if e != nil {
			return e
		}
		if !st.present {
			return nil
		}
		if st.running {
			return errors.New("stop tailnova-core.service manually before removing TailNova")
		}
		if _, e = s.command("disable", coreUnit); e != nil {
			return e
		}
		return s.clearRestartMarker()
	default:
		return errors.New("unknown package service operation")
	}
}
