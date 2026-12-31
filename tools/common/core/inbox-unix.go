//go:build linux || android

// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"fmt"
	"golang.org/x/sys/unix"
	"os"
	"syscall"
)

func tailnovaFileIdentity(_ *os.File, st os.FileInfo) (string, error) {
	raw, ok := st.Sys().(*syscall.Stat_t)
	if !ok {
		return "", fmt.Errorf("unknown file generation")
	}
	return fmt.Sprintf("%d:%d:%d:%d:%d:%d", raw.Dev, raw.Ino, raw.Ctim.Sec, raw.Ctim.Nsec, st.Size(), st.ModTime().UnixNano()), nil
}
func tailnovaSyncDirectory(root *os.Root) error {
	d, err := root.Open(".")
	if err != nil {
		return err
	}
	defer d.Close()
	return d.Sync()
}
func tailnovaRename(root *os.Root, _ string, from, to string) error {
	d, err := root.Open(".")
	if err != nil {
		return err
	}
	defer d.Close()
	fd := int(d.Fd())
	if err := unix.Renameat2(fd, from, fd, to, unix.RENAME_NOREPLACE); err != nil {
		return &os.LinkError{Op: "rename", Old: from, New: to, Err: err}
	}
	return d.Sync()
}
