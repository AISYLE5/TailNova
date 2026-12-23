// SPDX-License-Identifier: BSD-3-Clause
// The service remains controllable in both modes. Only its private tunnel worker
// is stopped/started. Never use or mutate the official service's node state.
package main

import (
	"context"
	"errors"
	"path/filepath"
	"strings"
	"time"

	"golang.org/x/sys/windows"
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
	if err != nil {
		return false
	}
	pf, err := windows.KnownFolderPath(windows.FOLDERID_ProgramFilesX64, 0)
	if err != nil {
		return false
	}
	image := filepath.Join(pf, "Tailscale", "tailscaled.exe")
	return strings.EqualFold(cfg.DisplayName, "Tailscale") && (strings.EqualFold(cfg.BinaryPathName, image) || strings.EqualFold(cfg.BinaryPathName, "\""+image+"\""))
}

// A denied query or a transitioning service never authorizes private networking.
// Wait for the old child to exit before starting its replacement.
func tailnovaSupervise(ctx context.Context, changes <-chan time.Time, allow func() bool, run func(context.Context)) {
	var stop context.CancelFunc
	var done chan struct{}
	defer func() {
		if stop != nil {
			stop()
			<-done
		}
	}()
	for {
		if allow() {
			if stop == nil {
				if ctx.Err() != nil {
					return
				}
				child, cancel := context.WithCancel(ctx)
				stop = cancel
				done = make(chan struct{})
				go func(finished chan struct{}) { defer close(finished); run(child) }(done)
			}
		} else if stop != nil {
			stop()
			<-done
			stop = nil
			done = nil
		}
		select {
		case <-ctx.Done():
			return
		case <-changes:
		case <-done:
			return // preserve upstream semantics on unexpected worker exit
		}
	}
}
func tailnovaRunCore(ctx context.Context, args []string, logf logger.Logf) {
	timer := time.NewTicker(1 * time.Second)
	defer timer.Stop()
	tailnovaSupervise(ctx, timer.C, tailnovaPrivateAllowed, func(child context.Context) { babysitProc(child, args, logf) })
}
