// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
)

func numbered(name string, n int) string {
	if n == 0 {
		return name
	}
	ext := filepath.Ext(name)
	for _, suffix := range []string{".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst"} {
		if strings.HasSuffix(name, suffix) {
			ext = suffix
			break
		}
	}
	if ext == name {
		ext = ""
	}
	return fmt.Sprintf("%s-%d%s", strings.TrimSuffix(name, ext), n, ext)
}

// Never overwrite a user file. A short write leaves the source queued.
func exportFile(dst *os.Root, dir, name string, src io.Reader, size int64) error {
	if name == "" || name == "." || name == ".." || filepath.Base(name) != name {
		return os.ErrInvalid
	}
	for i := 0; i <= 1000; i++ {
		path := filepath.Join(dir, numbered(name, i))
		out, err := dst.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0664)
		if os.IsExist(err) {
			continue
		}
		if err != nil {
			return err
		}
		_ = out.Chmod(0664) // Shared storage may enforce its own modes.
		n, err := io.Copy(out, src)
		if err == nil && size >= 0 && n != size {
			err = io.ErrUnexpectedEOF
		}
		if err == nil {
			err = out.Sync()
		}
		if e := out.Close(); err == nil {
			err = e
		}
		if err != nil {
			dst.Remove(path)
		}
		return err
	}
	return os.ErrExist
}
