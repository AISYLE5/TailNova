// SPDX-License-Identifier: BSD-3-Clause
package bridge

import "testing"

func TestClipboardPeer(t *testing.T) {
	for _, tc := range []struct {
		os   string
		want bool
	}{
		{"windows", true},
		{"Windows", true},
		{"linux", true},
		{"LINUX", true},
		{"android", true},
		{"ANDROID", true},
		{"ios", false},
		{"", false},
	} {
		if got := clipboardPeer(tc.os); got != tc.want {
			t.Errorf("clipboardPeer(%q) = %v, want %v", tc.os, got, tc.want)
		}
	}
}
