// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"time"

	"golang.org/x/sys/unix"
)

func moveDelivery(dst *os.Root, dir, path string) error {
	f, e := os.OpenFile(path, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK, 0)
	if e != nil {
		return e
	}
	defer f.Close()
	st, e := f.Stat()
	if e != nil || !st.Mode().IsRegular() {
		return os.ErrInvalid
	}
	name := filepath.Base(path)
	// Use a single no-clobber rename when the storage provider supports it.
	df, e := dst.Open(dir)
	if e != nil {
		return e
	}
	defer df.Close()
	for i := 0; i <= 1000; i++ {
		e = unix.Renameat2(unix.AT_FDCWD, path, int(df.Fd()), numbered(name, i), unix.RENAME_NOREPLACE)
		if e == nil {
			return nil
		}
		if os.IsExist(e) {
			continue
		}
		break
	}
	if e = exportFile(dst, dir, name, f, st.Size()); e != nil {
		return e
	}
	return os.Remove(path)
}

// Only this module-owned inbox is swept. The public receive folder may
// already contain unrelated files and must never be used as a staging area.
const dropDir = "/data/adb/tailscale/incoming"

func (s *service) deliver(pull bool) {
	s.delivery.Lock()
	s.delivery.pull = s.delivery.pull || pull
	if s.delivery.active {
		s.delivery.again = true
		s.delivery.Unlock()
		return
	}
	s.delivery.active = true
	for {
		pull = s.delivery.pull
		s.delivery.pull = false
		s.delivery.again = false
		s.delivery.Unlock()
		s.drain(pull)
		s.delivery.Lock()
		if !s.delivery.again {
			break
		}
	}
	s.delivery.active = false
	s.delivery.Unlock()
}

func (s *service) drain(pull bool) {
	if !wanted() {
		return
	}
	dst, e := os.OpenRoot("/storage")
	if e != nil {
		return
	}
	defer dst.Close()
	saved, err := readReceiveSetting(home + "/taildrop.dir")
	if err != nil {
		return
	}
	dir, e := prepareReceiveDir(dst, saved)
	if e != nil {
		return
	}
	count := 0
	entries, _ := os.ReadDir(dropDir)
	for _, entry := range entries {
		if !entry.Type().IsRegular() || strings.HasSuffix(entry.Name(), ".partial") {
			continue
		}
		if moveDelivery(dst, dir, filepath.Join(dropDir, entry.Name())) == nil {
			count++
		}
	}
	if pull {
		ctx, cancel := context.WithTimeout(context.Background(), time.Hour)
		defer cancel()
		pending, _ := s.client.WaitingFiles(ctx)
		for _, item := range pending {
			if filepath.Base(item.Name) != item.Name {
				continue
			}
			body, size, err := s.client.GetWaitingFile(ctx, item.Name)
			if err != nil {
				continue
			}
			err = exportFile(dst, dir, item.Name, body, size)
			body.Close()
			if err == nil {
				count++
				if e := s.client.DeleteWaitingFile(ctx, item.Name); e != nil {
					fmt.Fprintln(os.Stderr, "Taildrop acknowledgement:", e)
				}
			}
		}
	}
	if count > 0 {
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		exec.CommandContext(ctx, "/system/bin/am", "start", "-f", "0x10000000", "-n", "com.aisyle.tailnova/.ReceiveNotifier", "-a", "com.aisyle.tailnova.RECEIVED").Run()
	}
}
