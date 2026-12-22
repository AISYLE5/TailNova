// SPDX-License-Identifier: BSD-3-Clause
package bridge

import "testing"

func TestDesktopClipboardPeer(t *testing.T) {
	for _, tc := range []struct {
		os   string
		want bool
	}{
		{"windows", true},
		{"Windows", true},
		{"linux", true},
		{"LINUX", true},
		{"android", false},
		{"ios", false},
		{"", false},
	} {
		if got := desktopClipboardPeer(tc.os); got != tc.want {
			t.Errorf("desktopClipboardPeer(%q) = %v, want %v", tc.os, got, tc.want)
		}
	}
}
