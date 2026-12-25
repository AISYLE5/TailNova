// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"io"
	"path/filepath"
	"reflect"
	"testing"
)

func TestPromptCommandIsolatedPipe(t *testing.T) {
	root := "C:\\Program Files\\TailNova"
	text := "Sensitive diagnostic, quotes and shell symbols: \" & | < >"
	for _, ask := range []bool{false, true} {
		c := updaterPromptCommand(root, true, text, ask)
		wantFlag := "--updater-prompt-info"
		if ask {
			wantFlag = "--updater-prompt-confirm"
		}
		want := []string{filepath.Join(root, "TailNova.exe"), wantFlag, "zh"}
		if c.Dir != root || !reflect.DeepEqual(c.Args, want) || c.Path != want[0] || c.SysProcAttr != nil {
			t.Fatal(c.Args, c.Path, c.Dir)
		}
		read, err := io.ReadAll(c.Stdin)
		if err != nil || string(read) != text {
			t.Fatal(err, string(read))
		}
	}
}
func TestPromptExitNeverApprovesOnFailure(t *testing.T) {
	for _, tc := range []struct {
		ask          bool
		code         int
		err          error
		yes, failure bool
	}{
		{true, 0, nil, true, false}, {true, 1, errors.New("cancelled"), false, false},
		{true, 2, errors.New("display failed"), false, true}, {true, -1, errors.New("could not launch"), false, true},
		{false, 0, nil, true, false}, {false, 1, errors.New("invalid"), false, true},
		{false, 2, nil, false, true},
	} {
		yes, e := promptExit(tc.ask, tc.code, tc.err)
		if yes != tc.yes || (e != nil) != tc.failure {
			t.Fatal(tc, yes, e)
		}
	}
}
