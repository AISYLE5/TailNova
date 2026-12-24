// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

// Use SCM directly. A handoff must not launch a new PowerShell/CIM host
// for every status, stop and start operation.
const (
	scmConnect          = 0x0001
	serviceQueryConfig  = 0x0001
	serviceChangeConfig = 0x0002
	serviceQueryStatus  = 0x0004
	serviceStart        = 0x0010
	serviceStop         = 0x0020

	serviceControlStop  = 1
	serviceStopped      = 1
	serviceStartPending = 2
	serviceStopPending  = 3
	serviceRunning      = 4
	serviceDisabled     = 4

	errServiceAlreadyRunning = syscall.Errno(1056)
	errServiceNotActive      = syscall.Errno(1062)
	errServiceMissing        = syscall.Errno(1060)
)

var (
	scmDLL          = syscall.NewLazyDLL("advapi32.dll")
	scmOpenManager  = scmDLL.NewProc("OpenSCManagerW")
	scmOpenService  = scmDLL.NewProc("OpenServiceW")
	scmClose        = scmDLL.NewProc("CloseServiceHandle")
	scmQueryConfig  = scmDLL.NewProc("QueryServiceConfigW")
	scmQueryStatus  = scmDLL.NewProc("QueryServiceStatus")
	scmStart        = scmDLL.NewProc("StartServiceW")
	scmControl      = scmDLL.NewProc("ControlService")
	scmChangeConfig = scmDLL.NewProc("ChangeServiceConfigW")
	queryImage      = syscall.NewLazyDLL("kernel32.dll").NewProc("QueryFullProcessImageNameW")
)

type scmConfig struct {
	serviceType, startType, errorControl uint32
	binaryPath, loadOrderGroup           *uint16
	tagID                                uint32
	dependencies, serviceStartName, name *uint16
}
type scmStatus struct {
	serviceType, state, controls, exitCode, serviceExitCode, checkpoint, waitHint uint32
}

type serviceIdentity struct{ name, display, image string }

func identity(root, kind string) (serviceIdentity, error) {
	switch kind {
	case "private":
		return serviceIdentity{"TailNovaCore", "TailNova networking core", filepath.Join(root, "core", "tailscaled.exe")}, nil
	case "official":
		return serviceIdentity{"Tailscale", "Tailscale", filepath.Join(filepath.Dir(root), "Tailscale", "tailscaled.exe")}, nil
	}
	return serviceIdentity{}, errors.New("unknown backend")
}
func (s serviceIdentity) matches(display, image string) bool {
	return strings.EqualFold(display, s.display) &&
		(strings.EqualFold(image, s.image) || strings.EqualFold(image, "\""+s.image+"\""))
}

// QUERY_SERVICE_CONFIG embeds UTF-16 pointers into the caller's buffer.
// Keep all reads bounded to that buffer.
func configText(buf []byte, p *uint16) (string, error) {
	base, addr := uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(p))
	if addr < base || addr-base >= uintptr(len(buf)) || (addr-base)%2 != 0 {
		return "", errors.New("invalid service configuration")
	}
	words := unsafe.Slice(p, (len(buf)-int(addr-base))/2)
	for i, ch := range words {
		if ch == 0 {
			return syscall.UTF16ToString(words[:i]), nil
		}
	}
	return "", errors.New("unterminated service configuration")
}

func openSCM(root, kind string, access uint32) (syscall.Handle, bool, error) {
	id, e := identity(root, kind)
	if e != nil {
		return 0, false, e
	}
	manager, _, e := scmOpenManager.Call(0, 0, scmConnect)
	if manager == 0 {
		return 0, false, fmt.Errorf("open service manager: %w", e)
	}
	defer scmClose.Call(manager)
	name, _ := syscall.UTF16PtrFromString(id.name)
	h, _, e := scmOpenService.Call(manager, uintptr(unsafe.Pointer(name)), uintptr(serviceQueryConfig|serviceQueryStatus|access))
	if h == 0 {
		if errors.Is(e, errServiceMissing) {
			return 0, false, nil
		}
		return 0, false, fmt.Errorf("open %s: %w", id.name, e)
	}
	return syscall.Handle(h), true, nil
}
func verifiedConfig(h syscall.Handle, id serviceIdentity) (uint32, error) {
	// Windows bounds QueryServiceConfig's buffer to 8 KiB.
	buf := make([]byte, 8192)
	var needed uint32
	ok, _, e := scmQueryConfig.Call(uintptr(h), uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)), uintptr(unsafe.Pointer(&needed)))
	if ok == 0 {
		return 0, fmt.Errorf("query %s configuration: %w", id.name, e)
	}
	cfg := (*scmConfig)(unsafe.Pointer(&buf[0]))
	display, e := configText(buf, cfg.name)
	if e != nil {
		return 0, e
	}
	image, e := configText(buf, cfg.binaryPath)
	if e != nil {
		return 0, e
	}
	if !id.matches(display, image) {
		return 0, fmt.Errorf("unverified %s service", id.name)
	}
	if cfg.startType < modeAutomatic || cfg.startType > modeDisabled {
		return 0, errors.New("unexpected startup type")
	}
	return cfg.startType, nil
}
func readSCMStatus(h syscall.Handle) (scmStatus, error) {
	var s scmStatus
	ok, _, e := scmQueryStatus.Call(uintptr(h), uintptr(unsafe.Pointer(&s)))
	if ok == 0 {
		return s, fmt.Errorf("query service state: %w", e)
	}
	return s, nil
}

// The accepted stop/start control can return before the service publishes
// STOP_PENDING/START_PENDING. Wait for the requested terminal state, not just
// the first observation of either stable state.
func waitSCMState(query func() (scmStatus, error), maxWait time.Duration, target uint32) (scmStatus, error) {
	deadline := time.Now().Add(maxWait)
	for {
		s, e := query()
		if e != nil {
			return s, e
		}
		switch s.state {
		case serviceRunning, serviceStopped:
			if target == 0 || s.state == target {
				return s, nil
			}
			if target == serviceRunning && s.state == serviceStopped && s.exitCode != 0 {
				return s, fmt.Errorf("service stopped while starting (exit %d)", s.exitCode)
			}
		case serviceStartPending, serviceStopPending:
		default:
			return s, fmt.Errorf("service is not in a switchable state: %d", s.state)
		}
		if !time.Now().Before(deadline) {
			return s, errors.New("service transition timed out")
		}
		delay := time.Duration(s.waitHint) * time.Millisecond / 10
		if delay < 100*time.Millisecond {
			delay = 100 * time.Millisecond
		}
		if delay > 500*time.Millisecond {
			delay = 500 * time.Millisecond
		}
		time.Sleep(delay)
	}
}
func waitSCM(h syscall.Handle, maxWait time.Duration, target uint32) (scmStatus, error) {
	return waitSCMState(func() (scmStatus, error) { return readSCMStatus(h) }, maxWait, target)
}
func (s platformService) state(kind string) (unitState, error) {
	id, e := identity(s.root, kind)
	if e != nil {
		return unitState{}, e
	}
	h, present, e := openSCM(s.root, kind, 0)
	if e != nil || !present {
		return unitState{}, e
	}
	defer scmClose.Call(uintptr(h))
	mode, e := verifiedConfig(h, id)
	if e != nil {
		return unitState{}, e
	}
	status, e := waitSCM(h, 8*time.Second, 0)
	if e != nil {
		return unitState{}, e
	}
	return unitState{true, status.state == serviceRunning, mode != serviceDisabled}, nil
}
func (s platformService) change(kind string, on bool) error {
	id, e := identity(s.root, kind)
	if e != nil {
		return e
	}
	access := uint32(serviceStop)
	if on {
		access = serviceStart
	}
	h, present, e := openSCM(s.root, kind, access)
	if e != nil {
		return e
	}
	if !present {
		return missingCore
	}
	defer scmClose.Call(uintptr(h))
	mode, e := verifiedConfig(h, id)
	if e != nil {
		return e
	}
	status, e := waitSCM(h, 8*time.Second, 0)
	if e != nil {
		return e
	}
	if (status.state == serviceRunning) == on {
		if !on {
			return waitDaemonExit(id.image)
		}
		return nil
	}
	if on && mode == serviceDisabled {
		return missingCore
	}
	if on {
		// Verify the other service cannot be restarted just before invoking SCM.
		other := opposite(kind)
		st, e := s.state(other)
		if e != nil {
			return e
		}
		if st.running || st.present && st.startable {
			return errors.New("other core is not disabled")
		}
		oid, e := identity(s.root, other)
		if e != nil {
			return e
		}
		if e := waitDaemonExit(oid.image); e != nil {
			return e
		}

		ok, _, e := scmStart.Call(uintptr(h), 0, 0)
		if ok == 0 && !errors.Is(e, errServiceAlreadyRunning) {
			return fmt.Errorf("start %s: %w", id.name, e)
		}
	} else {
		ok, _, e := scmControl.Call(uintptr(h), serviceControlStop, uintptr(unsafe.Pointer(&status)))
		if ok == 0 && !errors.Is(e, errServiceNotActive) {
			return fmt.Errorf("stop %s: %w", id.name, e)
		}
	}
	want := uint32(serviceStopped)
	if on {
		want = serviceRunning
	}
	status, e = waitSCM(h, 40*time.Second, want)
	if e != nil {
		return e
	}
	if (status.state == serviceRunning) != on {
		return fmt.Errorf("%s did not reach the requested state (exit %d)", id.name, status.exitCode)
	}
	if !on {
		return waitDaemonExit(id.image)
	}
	return nil
}

// SCM may report STOPPED before its process exits; the upstream service also
// owns a separate /subproc daemon. Do not hand off DNS/routes until both exit.
func daemonExists(image string) (bool, error) {
	snapshot, e := syscall.CreateToolhelp32Snapshot(syscall.TH32CS_SNAPPROCESS, 0)
	if e != nil {
		return false, e
	}
	defer syscall.CloseHandle(snapshot)
	var p syscall.ProcessEntry32
	p.Size = uint32(unsafe.Sizeof(p))
	for e = syscall.Process32First(snapshot, &p); e == nil; e = syscall.Process32Next(snapshot, &p) {
		if !strings.EqualFold(syscall.UTF16ToString(p.ExeFile[:]), filepath.Base(image)) {
			continue
		}
		h, e := syscall.OpenProcess(0x1000, false, p.ProcessID)
		if errors.Is(e, syscall.Errno(87)) {
			continue
		} // exited since snapshot
		if e != nil {
			return false, e
		}
		var path [32768]uint16
		size := uint32(len(path))
		ok, _, q := queryImage.Call(uintptr(h), 0, uintptr(unsafe.Pointer(&path[0])), uintptr(unsafe.Pointer(&size)))
		var exit uint32
		exited := syscall.GetExitCodeProcess(h, &exit) == nil && exit != 259
		syscall.CloseHandle(h)
		if exited {
			continue
		}
		if ok == 0 {
			if errors.Is(q, syscall.Errno(6)) || errors.Is(q, syscall.Errno(87)) {
				continue
			}
			return false, q
		}
		if strings.EqualFold(syscall.UTF16ToString(path[:size]), image) {
			return true, nil
		}
	}
	if e != syscall.ERROR_NO_MORE_FILES {
		return false, e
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
func (s platformService) mode(k string) (uint32, error) {
	id, e := identity(s.root, k)
	if e != nil {
		return 0, e
	}
	h, present, e := openSCM(s.root, k, 0)
	if e != nil {
		return 0, e
	}
	if !present {
		return 0, missingCore
	}
	defer scmClose.Call(uintptr(h))
	return verifiedConfig(h, id)
}
func (s platformService) officialModeFile() string {
	return filepath.Join(s.root, ".official-start-mode")
}
func (s platformService) originalOfficialMode() (uint32, error) {
	p := s.officialModeFile()
	st, e := os.Lstat(p)
	if os.IsNotExist(e) {
		return 0, nil
	}
	if e != nil {
		return 0, e
	}
	if !st.Mode().IsRegular() || st.Size() != 1 {
		return 0, errors.New("invalid official startup backup")
	}
	b, e := os.ReadFile(p)
	if e != nil {
		return 0, e
	}
	if string(b) == "2" {
		return modeAutomatic, nil
	}
	if string(b) == "3" {
		return modeManual, nil
	}
	return 0, errors.New("invalid official startup backup")
}
func (s platformService) rememberOfficialMode(mode uint32) error {
	if mode != modeAutomatic && mode != modeManual {
		return errors.New("invalid original official mode")
	}
	old, e := s.originalOfficialMode()
	if e != nil {
		return e
	}
	if old != 0 {
		if old != mode {
			return errors.New("official startup policy changed externally; switch to official first")
		}
		return nil
	}
	f, e := os.OpenFile(s.officialModeFile(), os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if e != nil {
		return e
	}
	_, e = fmt.Fprint(f, mode)
	if e == nil {
		e = f.Sync()
	}
	e = errors.Join(e, f.Close())
	if e != nil {
		os.Remove(s.officialModeFile())
	}
	return e
}
func (s platformService) setMode(k string, mode uint32) error {
	if mode < modeAutomatic || mode > modeDisabled {
		return errors.New("invalid service startup mode")
	}
	id, e := identity(s.root, k)
	if e != nil {
		return e
	}
	h, p, e := openSCM(s.root, k, serviceChangeConfig)
	if e != nil {
		return e
	}
	if !p {
		return missingCore
	}
	defer scmClose.Call(uintptr(h))
	old, e := verifiedConfig(h, id)
	if e != nil {
		return e
	}
	if old == mode {
		return nil
	}

	const noChange = 0xffffffff
	ok, _, e := scmChangeConfig.Call(uintptr(h), noChange, uintptr(mode), noChange, 0, 0, 0, 0, 0, 0, 0)
	if ok == 0 {
		return fmt.Errorf("configure %s startup: %w", id.name, e)
	}
	actual, e := verifiedConfig(h, id)
	if e != nil {
		return e
	}
	if actual != mode {
		return errors.New("service startup policy changed externally")
	}
	return nil
}
func (s platformService) enableMode(k string) (uint32, error) {
	if k == "official" {
		m, e := s.originalOfficialMode()
		if e != nil {
			return 0, e
		}
		if m != 0 {
			return m, nil
		}
	}
	return modeAutomatic, nil
}
func (s platformService) finishPolicy(k string) error {
	if k != "official" {
		return nil
	}
	e := os.Remove(s.officialModeFile())
	if os.IsNotExist(e) {
		return nil
	}
	return e
}
