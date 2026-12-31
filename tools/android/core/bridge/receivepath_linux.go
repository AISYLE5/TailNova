// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"errors"
	"fmt"
	"golang.org/x/sys/unix"
	"os"
	"path"
	"regexp"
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
var removableVolume = regexp.MustCompile(`^[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}$|^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$`)

func storageRelative(saved string) (string, error) {
	dir, ok := strings.CutPrefix(saved, "/storage/")
	if !ok || dir == "" || path.Clean(saved) != saved || strings.ContainsAny(saved, "\x00\r\n") {
		return "", os.ErrInvalid
	}
	parts := strings.Split(dir, "/")
	var rel []string
	if len(parts) >= 3 && parts[0] == "emulated" && parts[1] == "0" {
		rel = parts[2:]
	} else if len(parts) >= 2 && removableVolume.MatchString(parts[0]) {
		rel = parts[1:]
	} else {
		return "", os.ErrInvalid
	}
	if strings.EqualFold(rel[0], "Android") && (len(rel) < 2 || !strings.EqualFold(rel[1], "media")) {
		return "", os.ErrInvalid
	}
	return dir, nil
}

func prepareReceiveDir(storage *os.Root, saved string) (string, error) {
	dir, err := storageRelative(receivePath(saved))
	if err != nil {
		return "", err
	}
	root, err := openStorageDir(storage, dir, true)
	if err != nil {
		return "", err
	}
	root.Close()
	return dir, nil
}

// Walk with no symlink following on any component and re-anchor the exact
// opened directory. The owner/removable volume itself must already exist.
func openStorageDir(storage *os.Root, dir string, create bool) (*os.Root, error) {
	root, err := storage.Open(".")
	if err != nil {
		return nil, err
	}
	defer root.Close()
	fd := int(root.Fd())
	if dir == "." {
		return storage.OpenRoot(".")
	}
	if path.IsAbs(dir) || path.Clean(dir) != dir || strings.HasPrefix(dir, "../") || dir == ".." {
		return nil, os.ErrInvalid
	}
	parts := strings.Split(dir, "/")
	volumeParts := 1
	if parts[0] == "emulated" {
		volumeParts = 2
	}
	for i, part := range parts {
		next, e := unix.Openat(fd, part, unix.O_RDONLY|unix.O_DIRECTORY|unix.O_NOFOLLOW|unix.O_CLOEXEC, 0)
		if create && errors.Is(e, unix.ENOENT) && i >= volumeParts {
			e = unix.Mkdirat(fd, part, 0755)
			if e == nil || errors.Is(e, unix.EEXIST) {
				next, e = unix.Openat(fd, part, unix.O_RDONLY|unix.O_DIRECTORY|unix.O_NOFOLLOW|unix.O_CLOEXEC, 0)
			}
		}
		if fd != int(root.Fd()) {
			unix.Close(fd)
		}
		if e != nil {
			return nil, e
		}
		fd = next
	}
	defer unix.Close(fd)
	return os.OpenRoot(fmt.Sprintf("/proc/self/fd/%d", fd))
}
