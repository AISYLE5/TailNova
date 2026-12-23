// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"os"
	"strings"
)

const downloadsPath = "/storage/emulated/0/Download/"
const defaultReceivePath = downloadsPath + "TailNova"

// Older apps wrote a plain default path even when the user pressed Reset.
// Only exact legacy public folders are aliases. Never scan or move their files.
func legacyReceivePath(path string) bool {
	name, ok := strings.CutPrefix(path, downloadsPath)
	return ok && (strings.EqualFold(name, "Taildrop") || strings.EqualFold(name, "tailscale"))
}

func receivePath(saved string) string {
	if saved == "" || legacyReceivePath(saved) {
		return defaultReceivePath
	}
	return strings.TrimPrefix(saved, "chosen:")
}

// Both the app and the old core must agree that this was the selected folder.
func canRestoreChoice(storage *os.Root, saved, choice string) bool {
	if !legacyReceivePath(choice) || (saved != choice && saved != explicitReceivePath(choice)) {
		return false
	}
	st, err := storage.Stat(strings.TrimPrefix(choice, "/storage/"))
	return err == nil && st.IsDir()
}

func prepareReceiveDir(storage *os.Root, saved string) (string, error) {
	dir, ok := strings.CutPrefix(receivePath(saved), "/storage/")
	if !ok {
		return "", os.ErrInvalid
	}
	if err := storage.MkdirAll(dir, 0755); err != nil {
		return "", err
	}
	return dir, nil
}

// A user may still deliberately pick a legacy-named folder in the chooser.
func explicitReceivePath(path string) string {
	if legacyReceivePath(path) {
		return "chosen:" + path
	}
	return path
}
