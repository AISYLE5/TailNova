// SPDX-License-Identifier: BSD-3-Clause
//go:build !ts_omit_drive

package ipnlocal

import (
	"errors"
	"testing"

	"tailscale.com/drive"
	"tailscale.com/types/views"
)

func TestTailNovaDriveGuard(t *testing.T) {
	docs := &drive.Share{Name: "docs", Path: "/original", As: "alice"}
	changed := &drive.Share{Name: "docs", Path: "/replacement", As: "alice"}
	other := &drive.Share{Name: "taken", Path: "/private", As: "bob"}
	check := func(name string, g TailNovaDriveGuard, rows []*drive.Share, old, target string, add bool, want error) {
		t.Run(name, func(t *testing.T) {
			if err := tailnovaCheckDriveEdit(g, views.SliceOfViews(rows).AsSlice(), old, target, add); !errors.Is(err, want) {
				t.Fatalf("got %v, want %v", err, want)
			}
		})
	}
	cas := TailNovaDriveGuard{Account: "42:node", Session: "current", Owner: "alice", Restricted: true, Expected: docs}
	create := TailNovaDriveGuard{Account: "42:node", Session: "current", Owner: "alice", Restricted: true, Create: true}
	cli := TailNovaDriveGuard{Owner: "alice", Restricted: true}
	check("own delete", cas, []*drive.Share{docs}, "docs", "", false, nil)
	check("stale path", cas, []*drive.Share{changed}, "docs", "", false, ErrTailNovaDriveChanged)
	check("stale owner", cas, []*drive.Share{{Name: "docs", Path: "/original", As: "bob"}}, "docs", "", false, ErrTailNovaDrivePermission)
	check("missing row", cas, nil, "docs", "", false, ErrTailNovaDriveChanged)
	check("target occupied", cas, []*drive.Share{docs, {Name: "new", Path: "/target", As: "alice"}}, "docs", "new", false, ErrTailNovaDriveChanged)
	check("target belongs to other", cas, []*drive.Share{docs, other}, "docs", "taken", false, ErrTailNovaDrivePermission)
	check("rename available", cas, []*drive.Share{docs}, "docs", "new", false, nil)
	check("add available", create, []*drive.Share{docs}, "", "new", true, nil)
	check("add cannot overwrite even own", create, []*drive.Share{docs}, "", "docs", true, ErrTailNovaDriveChanged)
	check("add cannot overwrite another user", create, []*drive.Share{other}, "", "taken", true, ErrTailNovaDrivePermission)
	check("legacy CLI cannot remove another user", cli, []*drive.Share{other}, "taken", "", false, ErrTailNovaDrivePermission)
	check("legacy CLI cannot overwrite another user", cli, []*drive.Share{other}, "", "taken", true, ErrTailNovaDrivePermission)
	check("legacy CLI own rename", cli, []*drive.Share{docs}, "docs", "new", false, nil)
	check("legacy admin override", TailNovaDriveGuard{}, []*drive.Share{other}, "taken", "", false, nil)
}
