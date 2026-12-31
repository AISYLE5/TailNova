//go:build windows

// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"fmt"
	"golang.org/x/sys/windows"
	"os"
	"path/filepath"
	"unsafe"
)

func tailnovaFileIdentity(f *os.File, st os.FileInfo) (string, error) {
	var info windows.ByHandleFileInformation
	if err := windows.GetFileInformationByHandle(windows.Handle(f.Fd()), &info); err != nil {
		return "", err
	}
	// ReFS uses 128-bit file IDs. Request the full identity when supported.
	var full struct {
		Volume uint64
		ID     [16]byte
	}
	// FileIdInfo=18, supported since Windows 8.
	if err := windows.GetFileInformationByHandleEx(windows.Handle(f.Fd()), 18, (*byte)(unsafe.Pointer(&full)), uint32(unsafe.Sizeof(full))); err == nil {
		return fmt.Sprintf("%d:%x:%d:%d:%d", full.Volume, full.ID, info.CreationTime.Nanoseconds(), info.LastWriteTime.Nanoseconds(), st.Size()), nil
	}
	if info.FileIndexHigh == 0 && info.FileIndexLow == 0 {
		return "", fmt.Errorf("unknown file generation")
	}
	return fmt.Sprintf("%d:%d:%d:%d:%d:%d", info.VolumeSerialNumber, info.FileIndexHigh, info.FileIndexLow, info.CreationTime.Nanoseconds(), info.LastWriteTime.Nanoseconds(), st.Size()), nil
}
func tailnovaRename(_ *os.Root, dir, from, to string) error {
	a, err := windows.UTF16PtrFromString(filepath.Join(dir, from))
	if err != nil {
		return err
	}
	b, err := windows.UTF16PtrFromString(filepath.Join(dir, to))
	if err != nil {
		return err
	}
	if err := windows.MoveFileEx(a, b, windows.MOVEFILE_WRITE_THROUGH); err != nil {
		return &os.LinkError{Op: "rename", Old: from, New: to, Err: err}
	}
	return nil
}

// The source name is retired only by a write-through, same-volume move.
// Tombstone deletion can safely be asynchronous.
func tailnovaSyncDirectory(_ *os.Root) error { return nil }
