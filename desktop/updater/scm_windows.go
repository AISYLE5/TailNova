// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

// Use SCM directly. Core updates must not launch a new PowerShell/CIM host
// for every status, stop and start operation.
const (
	scmConnect         = 0x0001
	serviceQueryConfig = 0x0001
	serviceQueryStatus = 0x0004
	serviceStart       = 0x0010
	serviceStop        = 0x0020

	serviceControlStop     = 1
	serviceStopped         = 1
	serviceStartPending    = 2
	serviceStopPending     = 3
	serviceRunning         = 4
	serviceContinuePending = 5
	servicePausePending    = 6
	servicePaused          = 7
	serviceDisabled        = 4

	errServiceAlreadyRunning = syscall.Errno(1056)
	errServiceNotActive      = syscall.Errno(1062)
	errServiceMissing        = syscall.Errno(1060)
)

var (
	scmDLL         = syscall.NewLazyDLL("advapi32.dll")
	scmOpenManager = scmDLL.NewProc("OpenSCManagerW")
	scmOpenService = scmDLL.NewProc("OpenServiceW")
	scmClose       = scmDLL.NewProc("CloseServiceHandle")
	scmQueryConfig = scmDLL.NewProc("QueryServiceConfigW")
	scmQueryStatus = scmDLL.NewProc("QueryServiceStatus")
	scmStart       = scmDLL.NewProc("StartServiceW")
	scmControl     = scmDLL.NewProc("ControlService")
	queryImage     = syscall.NewLazyDLL("kernel32.dll").NewProc("QueryFullProcessImageNameW")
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

func identity(root string) serviceIdentity {
	return serviceIdentity{"TailNovaCore", "TailNova networking core", filepath.Join(root, "core", "tailscaled.exe")}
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

func openSCM(root string, access uint32) (syscall.Handle, bool, error) {
	id := identity(root)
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

// Official Tailscale is queried with SERVICE_QUERY_STATUS only, never by the
// mutating TailNova service path. Installation policy is irrelevant.
func officialConflictState(state uint32) bool {
	return state >= serviceStartPending && state <= servicePaused
}

func officialSCMConflict() (bool, error) {
	manager, _, e := scmOpenManager.Call(0, 0, scmConnect)
	if manager == 0 {
		return false, fmt.Errorf("query official service manager: %w", e)
	}
	defer scmClose.Call(manager)
	name, _ := syscall.UTF16PtrFromString("Tailscale")
	h, _, e := scmOpenService.Call(manager, uintptr(unsafe.Pointer(name)), serviceQueryStatus)
	if h == 0 {
		if errors.Is(e, errServiceMissing) {
			return false, nil
		}
		return false, fmt.Errorf("query official service status: %w", e)
	}
	defer scmClose.Call(h)
	status, err := readSCMStatus(syscall.Handle(h))
	if err != nil {
		return false, err
	}
	if status.state != serviceStopped && !officialConflictState(status.state) {
		return false, fmt.Errorf("unexpected official service state: %d", status.state)
	}
	return officialConflictState(status.state), nil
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
	sawStarting := false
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
			if target == serviceRunning && s.state == serviceStopped {
				if s.exitCode != 0 {
					return s, fmt.Errorf("service stopped while starting (exit %d)", s.exitCode)
				}
				if sawStarting {
					return s, errCoreStopped
				}
			}
		case serviceStartPending, serviceStopPending:
			sawStarting = true
		default:
			return s, fmt.Errorf("service is not in a stable state: %d", s.state)
		}
		if !time.Now().Before(deadline) {
			if target == serviceRunning && s.state == serviceStopped && s.exitCode == 0 {
				// StartService acknowledged but the observer never saw the
				// brief START_PENDING state. No failure was reported.
				return s, errCoreStopped
			}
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
func (s platformService) state() (unitState, error) {
	id := identity(s.root)
	h, present, e := openSCM(s.root, 0)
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
func (s platformService) stoppedCleanly() (bool, error) {
	h, present, err := openSCM(s.root, 0)
	if err != nil || !present {
		return false, err
	}
	defer scmClose.Call(uintptr(h))
	if _, err = verifiedConfig(h, identity(s.root)); err != nil {
		return false, err
	}
	status, err := readSCMStatus(h)
	if err != nil || status.state != serviceStopped || status.exitCode != 0 {
		return false, err
	}
	if err = waitDaemonExit(identity(s.root).image); err != nil {
		return false, err
	}
	return true, nil
}
func (s platformService) change(on bool) error {
	id := identity(s.root)
	access := uint32(serviceStop)
	if on {
		access = serviceStart
	}
	h, present, e := openSCM(s.root, access)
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
	transitionWait := 8 * time.Second
	if !on {
		// Our guard may already be gracefully stopping the networking
		// child when this installer/update operation observes a conflict.
		transitionWait = 40 * time.Second
	}
	status, e := waitSCM(h, transitionWait, 0)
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
		if conflict, err := officialSCMConflict(); err != nil {
			return fmt.Errorf("%w: %v", errObservedConflict, err)
		} else if conflict {
			return errObservedConflict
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
	status, e = waitSCMState(func() (scmStatus, error) {
		if on {
			if conflict, err := officialSCMConflict(); err != nil {
				return scmStatus{}, fmt.Errorf("%w: %v", errObservedConflict, err)
			} else if conflict {
				return scmStatus{}, errObservedConflict
			}
		}
		return readSCMStatus(h)
	}, 40*time.Second, want)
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
// owns a separate /subproc daemon. Wait for these TailNova processes to exit before replacing the core.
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
