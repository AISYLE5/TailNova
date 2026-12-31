// SPDX-License-Identifier: BSD-3-Clause
//go:build !ts_omit_drive

package localapi

import (
	"tailscale.com/drive"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnauth"
	"tailscale.com/types/views"
	"testing"
)

func TestTailNovaDriveNotificationPrivacy(t *testing.T) {
	// Windows auth does not support shared-as UNIX owners; test empty redaction
	// there too. Operators preserve the original notification on either OS.
	rows := []*drive.Share{{Name: "alice", Path: "/alice/private", As: "alice"}, {Name: "bob", Path: "/bob/private", As: "bob"}}
	pv := (&ipn.Prefs{DriveShares: rows}).View()
	original := &ipn.Notify{Prefs: &pv, DriveShares: views.SliceOfViews(rows)}
	for _, tc := range []struct {
		name string
		h    Handler
		want int
	}{
		{"operator", Handler{PermitRead: true, PermitWrite: true}, 2},
		{"alice", Handler{PermitRead: true, Actor: &ipnauth.TestActor{Name: "alice"}}, func() int {
			if drive.AllowShareAs() {
				return 1
			}
			return 0
		}()},
		{"unknown", Handler{PermitRead: true}, 0},
	} {
		t.Run(tc.name, func(t *testing.T) {
			got := tc.h.tailnovaDriveNotify(original)
			if got.DriveShares.IsNil() || got.DriveShares.Len() != tc.want || got.Prefs.DriveShares().Len() != tc.want || tc.h.tailnovaDrivePrefs(pv).DriveShares().Len() != tc.want {
				t.Fatal("unexpected filtered share count")
			}
			if tc.want == 1 && (got.DriveShares.At(0).As() != "alice" || got.Prefs.DriveShares().At(0).As() != "alice") {
				t.Fatal("other user's share exposed")
			}
			if original.DriveShares.Len() != 2 || original.Prefs.DriveShares().Len() != 2 {
				t.Fatal("watcher mutated shared source")
			}
		})
	}
}
