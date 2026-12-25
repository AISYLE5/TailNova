// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"os"
	"path"
	"strings"
)

const downloadsPath = "/storage/emulated/0/Download/"
const defaultReceivePath = downloadsPath + "TailNova"

// A receive folder is a literal path, not a whitespace-trimmed setting.
// writeSetting stores one trailing newline; preserve spaces in the name.
func readReceiveSetting(file string) (string, error) {
	data, err := os.ReadFile(file)
	if os.IsNotExist(err) {
		return "", nil
	}
	return strings.TrimSuffix(string(data), "\n"), err
}

func receivePath(saved string) string {
	if saved == "" {
		return defaultReceivePath
	}
	return saved
}

// Validate the same absolute Android path for both setting and delivery,
// independently of the operating system running the host-side fixtures.
func storageRelative(saved string) (string, error) {
	dir, ok := strings.CutPrefix(saved, "/storage/")
	if !ok || dir == "" || path.Clean(saved) != saved || strings.ContainsAny(saved, "\x00\r\n") {
		return "", os.ErrInvalid
	}
	return dir, nil
}

func prepareReceiveDir(storage *os.Root, saved string) (string, error) {
	dir, err := storageRelative(receivePath(saved))
	if err != nil {
		return "", err
	}
	if err := storage.MkdirAll(dir, 0755); err != nil {
		return "", err
	}
	return dir, nil
}
