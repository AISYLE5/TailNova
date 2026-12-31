// SPDX-License-Identifier: BSD-3-Clause
//go:build !ts_omit_drive

package ipnlocal

import (
	"errors"

	"tailscale.com/drive"
	"tailscale.com/ipn"
	"tailscale.com/tnstate"
)

var ErrTailNovaDriveAccount = errors.New("TailNova share account changed")
var ErrTailNovaDriveChanged = errors.New("TailNova share changed or name already used")
var ErrTailNovaDrivePermission = errors.New("TailNova share access denied")

// TailNovaDriveGuard is created exclusively from the authenticated LocalAPI
// actor and the caller's optional account-bound compare-and-swap condition.
// Its owner is never a caller-supplied request field.
type TailNovaDriveGuard struct {
	Account    string
	Session    string
	Owner      string
	Restricted bool
	Create     bool
	Expected   *drive.Share
}

func (b *LocalBackend) tailnovaDriveAccountLocked(account, session string) error {
	if !b.DriveSharingEnabled() {
		return ErrTailNovaDrivePermission
	}
	if account == "" && session == "" {
		return nil
	}
	if session == "" || session != b.tailnovaSessionLocked() {
		return ErrTailNovaDriveAccount
	}
	if b.state != ipn.Running {
		return ErrTailNovaDriveAccount
	}
	nm := b.currentNode().NetMap()
	if nm == nil || !nm.SelfNode.Valid() || tnstate.PeerKey(nm.SelfNode.User(), nm.SelfNode.StableID()) != account {
		return ErrTailNovaDriveAccount
	}
	return nil
}

// All checks run with b.mu held, directly adjacent to the prefs mutation.
// Legacy internal callers without a guard retain upstream semantics; every
// LocalAPI caller is guarded, including legacy CLI clients.
func (b *LocalBackend) tailnovaDriveEditLocked(guards []TailNovaDriveGuard, old, target string, adding bool) error {
	if len(guards) == 0 {
		return nil
	}
	if len(guards) != 1 {
		return ErrTailNovaDrivePermission
	}
	g := guards[0]
	if err := b.tailnovaDriveAccountLocked(g.Account, g.Session); err != nil {
		return err
	}
	return tailnovaCheckDriveEdit(g, b.pm.prefs.DriveShares().AsSlice(), old, target, adding)
}

func tailnovaCheckDriveEdit(g TailNovaDriveGuard, rows []drive.ShareView, old, target string, adding bool) error {
	var previous, destination *drive.Share
	for _, row := range rows {
		if !row.Valid() {
			continue
		}
		if row.Name() == old {
			previous = row.AsStruct()
		}
		if row.Name() == target {
			destination = row.AsStruct()
		}
	}
	if g.Restricted && (g.Owner == "" || previous != nil && previous.As != g.Owner || destination != nil && destination.As != g.Owner) {
		return ErrTailNovaDrivePermission
	}
	if g.Account != "" {
		if adding {
			if !g.Create || g.Expected != nil || destination != nil {
				return ErrTailNovaDriveChanged
			}
		} else {
			if g.Create || g.Expected == nil || previous == nil || !drive.SharesEqual(previous, g.Expected) || target != "" && destination != nil {
				return ErrTailNovaDriveChanged
			}
		}
	}
	return nil
}

// Return an account-bound, owner-filtered snapshot while the same mutex
// protects the selected profile, rather than comparing status twice around a
// separately locked read (which admitted A→B→A races).
func (b *LocalBackend) TailNovaDriveShares(g TailNovaDriveGuard) ([]*drive.Share, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if err := b.tailnovaDriveAccountLocked(g.Account, g.Session); err != nil {
		return nil, err
	}
	out := make([]*drive.Share, 0)
	for _, s := range b.pm.prefs.DriveShares().All() {
		if s.Valid() && (!g.Restricted || (g.Owner != "" && s.As() == g.Owner)) {
			out = append(out, s.AsStruct())
		}
	}
	return out, nil
}
