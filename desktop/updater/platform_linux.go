// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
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
	if !st.present || !st.startable {
		return false, missingCore
	}
	return st.running, nil
}
func (s platformService) stop() error    { _, e := systemctl("stop", "tailnova-core.service"); return e }
func (s platformService) start() error   { _, e := systemctl("start", "tailnova-core.service"); return e }
func (s platformService) healthy() error { return health(s.root) }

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
func (s platformService) state(k string) (unitState, error) {
	for attempt := 0; attempt < 32; attempt++ {
		v, e := systemctl("show", "-p", "LoadState", "-p", "ActiveState", unitFor(k))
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
		if load == "not-found" && active == "inactive" {
			return unitState{}, nil
		}
		if load != "loaded" && load != "masked" {
			return unitState{}, errors.New("invalid or missing systemd unit")
		}
		switch active {
		case "active":
			return unitState{true, true, load == "loaded"}, nil
		case "inactive", "failed":
			return unitState{true, false, load == "loaded"}, nil
		}
		if active != "activating" && active != "deactivating" && active != "reloading" {
			break
		}
		time.Sleep(250 * time.Millisecond)
	}
	return unitState{}, errors.New("service is changing; refresh and retry")
}
func (s platformService) change(k string, on bool) error {
	action := "stop"
	if on {
		action = "start"
	}
	_, e := systemctl(action, unitFor(k))
	return e
}
func (s platformService) prepare(k string) error {
	if k == "official" {
		return prepareDaemon(s.root, k, "/usr/bin/tailscale", "")
	}
	return prepareDaemon(s.root, k, filepath.Join(s.root, "core", "tailscale"), filepath.Join(s.root, "core", "tailscaled"))
}
func (s platformService) check(k string) error {
	check := func() error {
		off, e := s.state("official")
		if e != nil {
			return e
		}
		priv, e := s.state("private")
		if e != nil {
			return e
		}
		if k == "official" && (!off.running || priv.running) || k == "private" && (off.running || !priv.running) {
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
