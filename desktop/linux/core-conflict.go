// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"errors"
	"fmt"
	"log"
	"os"
	"time"

	"github.com/godbus/dbus/v5"
)

const (
	tailnovaConflictExit                   = 78
	tailnovaSystemd                        = "org.freedesktop.systemd1"
	tailnovaManager                        = tailnovaSystemd + ".Manager"
	tailnovaProperties                     = "org.freedesktop.DBus.Properties"
	tailnovaOfficialUnit                   = "tailscaled.service"
	tailnovaManagerPath    dbus.ObjectPath = "/org/freedesktop/systemd1"
	tailnovaOfficialPath   dbus.ObjectPath = "/org/freedesktop/systemd1/unit/tailscaled_2eservice"
	tailnovaConflictMarker                 = "/run/tailnova-core/conflict-stop"
)

var errTailnovaConflict = errors.New("TailNova stopped for official Tailscale service safety; stop the official service manually before restarting TailNova")

// A unit that is not fully stopped must have exclusive network ownership.
func tailnovaConflictState(state string) (bool, error) {
	switch state {
	case "inactive", "failed":
		return false, nil
	case "active", "activating", "deactivating", "reloading", "refreshing", "maintenance":
		return true, nil
	default:
		return true, fmt.Errorf("unknown official service state %q", state)
	}
}

type tailnovaStateQuery func(context.Context) (string, error)

func tailnovaOfficialState(ctx context.Context, conn *dbus.Conn) (string, error) {
	ctx, cancel := context.WithTimeout(ctx, 3*time.Second)
	defer cancel()
	// GetUnit and Properties.Get only read the already-loaded unit, unlike
	// LoadUnit. A missing unit is explicitly distinguishable from bus failure.
	var unit dbus.ObjectPath
	err := conn.Object(tailnovaSystemd, tailnovaManagerPath).CallWithContext(ctx,
		tailnovaManager+".GetUnit", 0, tailnovaOfficialUnit).Store(&unit)
	if err != nil {
		var de dbus.Error
		var dep *dbus.Error
		if (errors.As(err, &de) && de.Name == tailnovaSystemd+".NoSuchUnit") ||
			(errors.As(err, &dep) && dep != nil && dep.Name == tailnovaSystemd+".NoSuchUnit") {
			return "inactive", nil
		}
		return "", err
	}
	var state dbus.Variant
	err = conn.Object(tailnovaSystemd, unit).CallWithContext(ctx,
		tailnovaProperties+".Get", 0, tailnovaSystemd+".Unit", "ActiveState").Store(&state)
	if err != nil {
		return "", err
	}
	value, ok := state.Value().(string)
	if !ok {
		return "", errors.New("official service ActiveState is not a string")
	}
	return value, nil
}

func tailnovaCheckOfficial(ctx context.Context, query tailnovaStateQuery) error {
	state, err := query(ctx)
	if err == nil {
		var blocked bool
		blocked, err = tailnovaConflictState(state)
		if err == nil {
			if blocked {
				return fmt.Errorf("%w (official state: %s)", errTailnovaConflict, state)
			}
			return nil
		}
	}
	return fmt.Errorf("%w (cannot establish official service state: %v)", errTailnovaConflict, err)
}

func tailnovaConflictPreflight() int {
	conn, err := dbus.ConnectSystemBus()
	if err == nil {
		defer conn.Close()
		err = tailnovaCheckOfficial(context.Background(), func(ctx context.Context) (string, error) {
			return tailnovaOfficialState(ctx, conn)
		})
	}
	if err != nil {
		log.Printf("TailNova startup blocked: %v", err)
		return 1 // systemd ExecCondition skips startup without a failure restart.
	}
	return 0
}

// Process notifications in arrival order. An active notification must not be
// erased by a subsequent inactive query: once blocked, the user restarts us.
func tailnovaWatchOfficial(ctx context.Context, closed <-chan struct{}, signals <-chan *dbus.Signal,
	query tailnovaStateQuery, stop func(error)) {
	for {
		select {
		case <-ctx.Done():
			return
		case <-closed:
			if ctx.Err() == nil {
				stop(fmt.Errorf("%w (system service bus disconnected)", errTailnovaConflict))
			}
			return
		case signal, ok := <-signals:
			if !ok {
				if ctx.Err() == nil {
					stop(fmt.Errorf("%w (service state notifications closed)", errTailnovaConflict))
				}
				return
			}
			if signal == nil {
				continue
			}
			switch signal.Name {
			case "org.freedesktop.DBus.NameOwnerChanged":
				if len(signal.Body) == 3 && signal.Body[0] == tailnovaSystemd {
					stop(fmt.Errorf("%w (system service manager changed)", errTailnovaConflict))
					return
				}
				continue
			case tailnovaProperties + ".PropertiesChanged":
				if signal.Path != tailnovaOfficialPath || len(signal.Body) != 3 || signal.Body[0] != tailnovaSystemd+".Unit" {
					continue
				}
				if changed, ok := signal.Body[1].(map[string]dbus.Variant); ok {
					if value, ok := changed["ActiveState"]; ok {
						state, ok := value.Value().(string)
						blocked, err := tailnovaConflictState(state)
						if !ok || blocked || err != nil {
							stop(fmt.Errorf("%w (official state notification: %q)", errTailnovaConflict, state))
							return
						}
					}
				}
			case tailnovaManager + ".UnitNew", tailnovaManager + ".UnitRemoved":
				if len(signal.Body) < 1 || signal.Body[0] != tailnovaOfficialUnit {
					continue
				}
			default:
				continue
			}
			if err := tailnovaCheckOfficial(ctx, query); err != nil && ctx.Err() == nil {
				stop(err)
				return
			}
		}
	}
}

func tailnovaConflictGuard(standardService bool) (context.Context, func(), error) {
	conn, err := dbus.ConnectSystemBus()
	if err != nil {
		return nil, nil, fmt.Errorf("%w (%v)", errTailnovaConflict, err)
	}
	ctx, cancel := context.WithCancelCause(context.Background())
	signals := make(chan *dbus.Signal, 32)
	conn.Signal(signals)
	setup, finish := context.WithTimeout(ctx, 5*time.Second)
	defer finish()
	fail := func(err error) (context.Context, func(), error) {
		cancel(err)
		conn.Close()
		return nil, nil, fmt.Errorf("%w (service state subscription: %v)", errTailnovaConflict, err)
	}
	matches := [][]dbus.MatchOption{
		{dbus.WithMatchSender(tailnovaSystemd), dbus.WithMatchObjectPath(tailnovaOfficialPath), dbus.WithMatchInterface(tailnovaProperties), dbus.WithMatchMember("PropertiesChanged")},
		{dbus.WithMatchSender(tailnovaSystemd), dbus.WithMatchObjectPath(tailnovaManagerPath), dbus.WithMatchInterface(tailnovaManager), dbus.WithMatchMember("UnitNew"), dbus.WithMatchArg(0, tailnovaOfficialUnit)},
		{dbus.WithMatchSender(tailnovaSystemd), dbus.WithMatchObjectPath(tailnovaManagerPath), dbus.WithMatchInterface(tailnovaManager), dbus.WithMatchMember("UnitRemoved"), dbus.WithMatchArg(0, tailnovaOfficialUnit)},
		{dbus.WithMatchSender("org.freedesktop.DBus"), dbus.WithMatchInterface("org.freedesktop.DBus"), dbus.WithMatchMember("NameOwnerChanged"), dbus.WithMatchArg(0, tailnovaSystemd)},
	}
	for _, match := range matches {
		if err := conn.AddMatchSignalContext(setup, match...); err != nil {
			return fail(err)
		}
	}
	if err := conn.Object(tailnovaSystemd, tailnovaManagerPath).CallWithContext(setup, tailnovaManager+".Subscribe", 0).Err; err != nil {
		return fail(err)
	}
	query := func(ctx context.Context) (string, error) { return tailnovaOfficialState(ctx, conn) }
	if err := tailnovaCheckOfficial(setup, query); err != nil {
		return fail(err)
	}
	stop := func(err error) {
		if standardService {
			// Keep ExecStopPost from restarting the shared DNS daemon.
			if e := os.WriteFile(tailnovaConflictMarker, nil, 0600); e != nil {
				log.Printf("TailNova conflict marker: %v", e)
			}
		}
		log.Print(err)
		cancel(err)
	}
	done := make(chan struct{})
	go func() {
		defer close(done)
		tailnovaWatchOfficial(ctx, conn.Context().Done(), signals, query, stop)
	}()
	return ctx, func() { cancel(nil); conn.Close(); <-done }, nil
}
