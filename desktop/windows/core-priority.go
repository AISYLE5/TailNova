// SPDX-License-Identifier: BSD-3-Clause
// Private networking is authorized only while the official service cannot start.
// Never keep a passive service that automatically takes over after a crash.
package main

import (
	"context"
	"errors"
	"path/filepath"
	"strings"

	"golang.org/x/sys/windows"
	"golang.org/x/sys/windows/registry"
	"golang.org/x/sys/windows/svc"
	"golang.org/x/sys/windows/svc/mgr"
	"tailscale.com/types/logger"
)

func tailnovaPrivateAllowed() bool {
	scm, err := windows.OpenSCManager(nil, nil, windows.SC_MANAGER_CONNECT)
	if err != nil {
		return false
	}
	defer windows.CloseServiceHandle(scm)
	n, _ := windows.UTF16PtrFromString("Tailscale")
	h, err := windows.OpenService(scm, n, windows.SERVICE_QUERY_STATUS|windows.SERVICE_QUERY_CONFIG)
	if errors.Is(err, windows.ERROR_SERVICE_DOES_NOT_EXIST) {
		return true
	}
	if err != nil {
		return false
	}
	s := mgr.Service{Handle: h}
	defer s.Close()
	state, err := s.Query()
	if err != nil || state.State != svc.Stopped {
		return false
	}
	cfg, err := s.Config()
	if err != nil || cfg.StartType != mgr.StartDisabled {
		return false
	}
	pf, err := windows.KnownFolderPath(windows.FOLDERID_ProgramFilesX64, 0)
	if err != nil {
		return false
	}
	image := filepath.Join(pf, "Tailscale", "tailscaled.exe")
	return strings.EqualFold(cfg.DisplayName, "Tailscale") && (strings.EqualFold(cfg.BinaryPathName, image) || strings.EqualFold(cfg.BinaryPathName, "\""+image+"\""))
}

// Arm change notification before checking SCM, including creation of a new
// official service. An external installer or administrator can re-enable the
// official service; in that case exit the entire private service, not just its
// worker. There is no automatic failover or periodic SCM polling.
func tailnovaRunCore(ctx context.Context, args []string, logf logger.Logf) {
	key, err := registry.OpenKey(registry.LOCAL_MACHINE, `SYSTEM\CurrentControlSet\Services`, registry.NOTIFY)
	if err != nil {
		logf("cannot observe official service configuration: %v", err)
		return
	}
	defer key.Close()
	tailnovaWatchCore(ctx, key, tailnovaPrivateAllowed, func(child context.Context) { babysitProc(child, args, logf) })
}
func tailnovaWatchCore(ctx context.Context, key registry.Key, allow func() bool, run func(context.Context)) {
	changed, err := windows.CreateEvent(nil, 0, 0, nil)
	if err != nil {
		return
	}
	defer windows.CloseHandle(changed)
	finished, err := windows.CreateEvent(nil, 1, 0, nil)
	if err != nil {
		return
	}
	defer windows.CloseHandle(finished)
	child, cancel := context.WithCancel(ctx)
	var workerDone chan struct{}
	cancelDone := make(chan struct{})
	go func() { defer close(cancelDone); <-child.Done(); windows.SetEvent(finished) }()
	defer func() {
		cancel()
		<-cancelDone
		if workerDone != nil {
			<-workerDone
		}
	}()
	const notify = windows.REG_NOTIFY_CHANGE_NAME | windows.REG_NOTIFY_CHANGE_LAST_SET | windows.REG_NOTIFY_THREAD_AGNOSTIC
	for {
		if err := windows.RegNotifyChangeKeyValue(windows.Handle(key), true, notify, changed, true); err != nil {
			return
		}
		if child.Err() != nil || !allow() {
			return
		}
		if workerDone == nil {
			workerDone = make(chan struct{})
			go func() { defer close(workerDone); run(child); windows.SetEvent(finished) }()
		}
		result, err := windows.WaitForMultipleObjects([]windows.Handle{finished, changed}, false, windows.INFINITE)
		if err != nil || result != windows.WAIT_OBJECT_0+1 {
			return
		}
	}
}
