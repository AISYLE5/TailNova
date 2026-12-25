// SPDX-License-Identifier: BSD-3-Clause

package main

import (
	"errors"
	"fmt"
	"sync/atomic"

	"golang.org/x/sys/windows"
)

// This guard exists only in the bundled Windows SCM parent, which owns the
// networking subprocess. Observe the official service with read-only access.
// No official control, configuration, process or networking API is called.
type tailnovaConflictWatch struct {
	manager, service        windows.Handle
	databaseSub, serviceSub uintptr
	callback                uintptr
	changed                 chan struct{}
	inventory, active       atomic.Bool
}

const tailnovaActiveNotification = windows.SERVICE_NOTIFY_START_PENDING |
	windows.SERVICE_NOTIFY_RUNNING | windows.SERVICE_NOTIFY_STOP_PENDING |
	windows.SERVICE_NOTIFY_CONTINUE_PENDING | windows.SERVICE_NOTIFY_PAUSE_PENDING |
	windows.SERVICE_NOTIFY_PAUSED

func tailnovaOfficialActive(state uint32) bool {
	return state >= windows.SERVICE_START_PENDING && state <= windows.SERVICE_PAUSED
}

// An activation is latched until we stop our own service. The callback must
// not invoke SCM or block; subscription refresh and reads run on Execute's
// existing service event loop, not a polling goroutine.
func (w *tailnovaConflictWatch) notified(mask, source uintptr) uintptr {
	if source == 1 || mask&windows.SERVICE_NOTIFY_DELETE_PENDING != 0 {
		w.inventory.Store(true)
	}
	if source == 0 && mask&tailnovaActiveNotification != 0 {
		w.active.Store(true)
	}
	select {
	case w.changed <- struct{}{}:
	default:
	}
	return 0
}

func tailnovaWatchOfficial() (*tailnovaConflictWatch, error) {
	w := &tailnovaConflictWatch{changed: make(chan struct{}, 1)}
	manager, err := windows.OpenSCManager(nil, nil, windows.SC_MANAGER_CONNECT|windows.SC_MANAGER_ENUMERATE_SERVICE)
	if err != nil {
		return nil, fmt.Errorf("open service manager: %w", err)
	}
	w.manager = manager
	// The callback is allocated once per SCM parent process and retained until
	// it exits. The database subscription covers service creation while absent.
	w.callback = windows.NewCallback(w.notified)
	if err := windows.SubscribeServiceChangeNotifications(manager, windows.SC_EVENT_DATABASE_CHANGE, w.callback, 1, &w.databaseSub); err != nil {
		w.close()
		return nil, fmt.Errorf("watch service inventory: %w", err)
	}
	w.inventory.Store(true)
	return w, nil
}

func (w *tailnovaConflictWatch) closeService() {
	if w.serviceSub != 0 {
		windows.UnsubscribeServiceChangeNotifications(w.serviceSub)
		w.serviceSub = 0
	}
	if w.service != 0 {
		windows.CloseServiceHandle(w.service)
		w.service = 0
	}
}

func (w *tailnovaConflictWatch) close() {
	w.closeService()
	if w.databaseSub != 0 {
		windows.UnsubscribeServiceChangeNotifications(w.databaseSub)
		w.databaseSub = 0
	}
	if w.manager != 0 {
		windows.CloseServiceHandle(w.manager)
		w.manager = 0
	}
}

// Arm status notification before reading. Inventory changes that race the
// lookup leave an event queued, and a just-started service's active event is
// latched even if it changes state before the event is processed.
func (w *tailnovaConflictWatch) check() (bool, error) {
	if w.active.Load() {
		return true, nil
	}
	if w.inventory.Swap(false) {
		w.closeService()
		name, _ := windows.UTF16PtrFromString("Tailscale")
		h, err := windows.OpenService(w.manager, name, windows.SERVICE_QUERY_STATUS)
		if err != nil {
			if errors.Is(err, windows.ERROR_SERVICE_DOES_NOT_EXIST) {
				return w.active.Load(), nil
			}
			return false, fmt.Errorf("open official Tailscale service (read-only): %w", err)
		}
		w.service = h
		if err := windows.SubscribeServiceChangeNotifications(h, windows.SC_EVENT_STATUS_CHANGE, w.callback, 0, &w.serviceSub); err != nil {
			return false, fmt.Errorf("watch official service status: %w", err)
		}
	}
	if w.service == 0 {
		return w.active.Load(), nil
	}
	var status windows.SERVICE_STATUS
	if err := windows.QueryServiceStatus(w.service, &status); err != nil {
		return false, fmt.Errorf("query official service status: %w", err)
	}
	if status.CurrentState != windows.SERVICE_STOPPED && !tailnovaOfficialActive(status.CurrentState) {
		return false, fmt.Errorf("unexpected official service state: %d", status.CurrentState)
	}
	return tailnovaOfficialActive(status.CurrentState) || w.active.Load(), nil
}
