// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"syscall"

	"golang.org/x/sys/unix"
)

const (
	allocating = "allocating"
	copying    = "copying"
	prepared   = "prepared"
	committed  = "committed"
)

type inboxReceipt struct {
	ID, Name            string
	Size                int64
	Phase, Temp, Target string
	Dev, Ino            uint64
	Digest              string
}

func receiptPath(dir, id string) string { return filepath.Join(dir, id) }

func clearReceipt(record string) error {
	if err := os.Remove(record); err != nil && !os.IsNotExist(err) {
		return err
	}
	return syncDirectory(filepath.Dir(record))
}

func saveInboxReceipt(record string, r inboxReceipt) error {
	data, err := json.Marshal(r)
	if err != nil {
		return err
	}
	return writeAtomic(record, string(data), true)
}

func loadInboxReceipt(record string) (inboxReceipt, error) {
	var r inboxReceipt
	f, err := os.OpenFile(record, os.O_RDONLY|syscall.O_NOFOLLOW, 0)
	if err != nil {
		return r, err
	}
	defer f.Close()
	data, err := io.ReadAll(io.LimitReader(f, 32769))
	if err != nil {
		return r, err
	}
	if len(data) > 32768 || json.Unmarshal(data, &r) != nil ||
		!validInboxID(r.ID) || filepath.Base(record) != r.ID || !validWaitingName(r.Name) || r.Size < 0 ||
		!filepath.IsLocal(r.Temp) || filepath.Clean(r.Temp) != r.Temp ||
		!strings.HasPrefix(filepath.Base(r.Temp), ".tailnova-") || !strings.HasSuffix(r.Temp, ".part") ||
		(r.Phase != allocating && r.Phase != copying && r.Phase != prepared && r.Phase != committed) {
		return r, fmt.Errorf("invalid inbox receipt")
	}
	if r.Phase == prepared || r.Phase == committed {
		if digest, e := hex.DecodeString(r.Digest); e != nil || len(digest) != sha256.Size {
			return r, os.ErrInvalid
		}
		if !filepath.IsLocal(r.Target) || filepath.Dir(r.Target) != filepath.Dir(r.Temp) ||
			!validWaitingName(filepath.Base(r.Target)) || r.Target == r.Temp {
			return r, fmt.Errorf("invalid inbox publication record")
		}
	} else if r.Target != "" {
		return r, os.ErrInvalid
	}
	if r.Phase != allocating && r.Ino == 0 {
		return r, os.ErrInvalid
	}
	return r, nil
}

func sameInboxInode(info os.FileInfo, r inboxReceipt) bool {
	if info == nil || !info.Mode().IsRegular() {
		return false
	}
	stat, ok := info.Sys().(*syscall.Stat_t)
	return ok && stat.Dev == r.Dev && stat.Ino == r.Ino
}

// A directory fsync is mandatory before acknowledging a delivery. Android's
// emulated-storage FUSE may not implement it; syncfs on the same opened
// filesystem is the conservative fallback, not a silent success.
func syncInboxDir(dir *os.File) error {
	err := dir.Sync()
	if errors.Is(err, unix.EINVAL) || errors.Is(err, unix.ENOTSUP) {
		return unix.Syncfs(int(dir.Fd()))
	}
	return err
}

func publishNoReplace(dir *os.File, root *os.Root, tmp, target string) error {
	fd := int(dir.Fd())
	err := unix.Renameat2(fd, tmp, fd, target, unix.RENAME_NOREPLACE)
	if errors.Is(err, unix.EINVAL) || errors.Is(err, unix.ENOSYS) || errors.Is(err, unix.ENOTSUP) {
		return root.Link(tmp, target)
	}
	return err
}

type inboxHooks struct {
	// Host fault injection. A failure here simulates interruption before the
	// next durable state transition; production leaves this nil.
	after   func(string) error
	syncDir func(*os.File) error
	publish func(*os.File, *os.Root, string, string) error
}

func (h inboxHooks) checkpoint(phase string) error {
	if h.after != nil {
		return h.after(phase)
	}
	return nil
}
func (h inboxHooks) durableDir(dir *os.File) error {
	if h.syncDir != nil {
		return h.syncDir(dir)
	}
	return syncInboxDir(dir)
}

// Stage exactly one source generation. Every durable state carries the same
// random temporary path and file identity; never use a name-only cleanup/ACK.
func stageInbox(dst *os.Root, dir string, item waitingDelivery, src io.Reader, record string,
	validate func() error, hooks inboxHooks) error {
	if !validWaitingName(item.Name) || !validInboxID(item.ID) || item.Size < 0 {
		return os.ErrInvalid
	}
	if err := validate(); err != nil {
		return err
	}
	r := inboxReceipt{ID: item.ID, Name: item.Name, Size: item.Size, Phase: allocating,
		Temp: filepath.Join(dir, ".tailnova-"+rand.Text()+".part")}
	if err := saveInboxReceipt(record, r); err != nil {
		return err
	}
	if err := hooks.checkpoint(allocating); err != nil {
		return err
	}
	root, err := openStorageDir(dst, dir, false)
	if err != nil {
		return err
	}
	defer root.Close()
	tmp := filepath.Base(r.Temp)
	out, err := root.OpenFile(tmp, os.O_WRONLY|os.O_CREATE|os.O_EXCL|syscall.O_NOFOLLOW, 0664)
	if err != nil {
		return err
	}
	defer out.Close()
	if err := hooks.checkpoint("created"); err != nil {
		return err
	}
	info, err := out.Stat()
	if err != nil {
		return err
	}
	stat, ok := info.Sys().(*syscall.Stat_t)
	if !ok || !info.Mode().IsRegular() || stat.Ino == 0 {
		return os.ErrInvalid
	}
	r.Dev, r.Ino, r.Phase = stat.Dev, stat.Ino, copying
	if err := saveInboxReceipt(record, r); err != nil {
		return err
	}
	if err := hooks.checkpoint(copying); err != nil {
		return err
	}
	digest := sha256.New()
	if _, err := io.CopyN(io.MultiWriter(out, digest), src, item.Size); err != nil {
		return err
	}
	var extra [1]byte
	if n, err := io.ReadFull(src, extra[:]); n != 0 || err != io.EOF {
		return fmt.Errorf("inbox size changed")
	}
	if err := out.Sync(); err != nil {
		return err
	}
	if err := out.Close(); err != nil {
		return err
	}
	df, err := root.Open(".")
	if err != nil {
		return err
	}
	err = hooks.durableDir(df)
	df.Close()
	if err != nil {
		return err
	}
	if err := validate(); err != nil {
		return err
	}
	r.Digest = hex.EncodeToString(digest.Sum(nil))
	r.Phase = prepared
	r.Target = filepath.Join(dir, item.Name)
	if err := saveInboxReceipt(record, r); err != nil {
		return err
	}
	if err := hooks.checkpoint(prepared); err != nil {
		return err
	}
	return publishInbox(dst, record, r, validate, hooks)
}

// Resume a prepared rename/link or recognize it if the previous process
// published the matching inode before it could mark the journal committed.
func verifyInboxFile(f *os.File, r inboxReceipt) error {
	before, err := f.Stat()
	if err != nil {
		return err
	}
	h := sha256.New()
	n, err := io.Copy(h, io.LimitReader(f, r.Size+1))
	if err != nil {
		return err
	}
	after, err := f.Stat()
	if err != nil {
		return err
	}
	if n != r.Size || !sameInboxInode(after, r) || after.Size() != r.Size ||
		!before.ModTime().Equal(after.ModTime()) || hex.EncodeToString(h.Sum(nil)) != r.Digest {
		return fmt.Errorf("inbox content changed: %w", os.ErrInvalid)
	}
	return nil
}

func publishInbox(dst *os.Root, record string, r inboxReceipt, validate func() error, hooks inboxHooks) error {
	dir := filepath.Dir(r.Temp)
	root, err := openStorageDir(dst, dir, false)
	if err != nil {
		return err
	}
	defer root.Close()
	df, err := root.Open(".")
	if err != nil {
		return err
	}
	defer df.Close()
	tmp := filepath.Base(r.Temp)
	recorded := r.Target
	for attempt := 0; attempt <= 1000; attempt++ {
		if err := validate(); err != nil {
			return err
		}
		target := filepath.Base(r.Target)
		final, finalErr := root.Lstat(target)
		temp, tempErr := root.Lstat(tmp)
		if finalErr == nil && sameInboxInode(final, r) && final.Size() == r.Size {
			// The fallback link may leave two links to the exact same file.
			if tempErr == nil {
				if !sameInboxInode(temp, r) {
					return fmt.Errorf("inbox temporary identity changed")
				}
				if err := root.Remove(tmp); err != nil {
					return err
				}
			} else if !os.IsNotExist(tempErr) {
				return tempErr
			}
			// Re-anchor the durable directory and verify the recorded final
			// name still points at this exact inode before committing.
			currentRoot, e := openStorageDir(dst, dir, false)
			if e != nil {
				return e
			}
			current, e := currentRoot.Lstat(target)
			currentRoot.Close()
			if e != nil || !sameInboxInode(current, r) || current.Size() != r.Size {
				return fmt.Errorf("inbox target identity changed")
			}
			f, err := root.OpenFile(target, os.O_RDONLY|syscall.O_NOFOLLOW, 0)
			if err != nil {
				return err
			}
			info, statErr := f.Stat()
			if statErr == nil && (!sameInboxInode(info, r) || info.Size() != r.Size) {
				statErr = os.ErrInvalid
			}
			if statErr == nil {
				statErr = verifyInboxFile(f, r)
				if statErr == nil {
					statErr = f.Sync()
				}
			}
			closeErr := f.Close()
			if statErr != nil || closeErr != nil {
				return errors.Join(statErr, closeErr)
			}
			if err := hooks.durableDir(df); err != nil {
				return err
			}
			if err := hooks.checkpoint("directory-synced"); err != nil {
				return err
			}
			if err := validate(); err != nil {
				return err
			}
			r.Phase = committed
			if err := saveInboxReceipt(record, r); err != nil {
				return err
			}
			return hooks.checkpoint(committed)
		}
		// A missing/replaced temp cannot prove whether publication succeeded;
		// keep the source and journal instead of replaying or acknowledging.
		if tempErr != nil || !sameInboxInode(temp, r) || temp.Size() != r.Size {
			return fmt.Errorf("inbox publication uncertain: %w", os.ErrInvalid)
		}
		if finalErr != nil && !os.IsNotExist(finalErr) {
			return finalErr
		}
		if finalErr != nil {
			// Sync the chosen name before publication, never for each
			// already occupied suffix while looking for a free name.
			if r.Target != recorded {
				if err = saveInboxReceipt(record, r); err != nil {
					return err
				}
				recorded = r.Target
			}
			if err := validate(); err != nil {
				return err
			}
			publish := hooks.publish
			if publish == nil {
				publish = publishNoReplace
			}
			err = publish(df, root, tmp, target)
			if err == nil {
				if err := hooks.checkpoint("published"); err != nil {
					return err
				}
				// Observe matching target and durably commit next iteration.
				attempt--
				continue
			}
			if !os.IsExist(err) {
				return err
			}
		}
		if attempt == 1000 {
			break
		}
		next := numbered(r.Name, attempt+1)
		if next == target || !validWaitingName(next) {
			continue
		}
		r.Target = filepath.Join(dir, next)
	}
	return os.ErrExist
}

// recoverInbox returns true only for a durably committed receipt. An
// incomplete known inode can be discarded and retried; an unknown/replaced
// inode or missing prepared publication is never guessed.
func recoverInbox(dst *os.Root, record string, item waitingDelivery, validate func() error,
	hooks inboxHooks) (bool, error) {
	r, err := loadInboxReceipt(record)
	if os.IsNotExist(err) {
		return false, nil
	}
	if err != nil {
		return false, err
	}
	if r.ID != item.ID || r.Name != item.Name || r.Size != item.Size {
		return false, os.ErrInvalid
	}
	if err = validate(); err != nil {
		return false, err
	}
	switch r.Phase {
	case committed:
		return true, nil
	case prepared:
		// Never publish corrupted staged bytes during crash recovery.
		if root, e := openStorageDir(dst, filepath.Dir(r.Temp), false); e == nil {
			f, e := root.OpenFile(filepath.Base(r.Temp), os.O_RDONLY|syscall.O_NOFOLLOW, 0)
			if e == nil {
				e = verifyInboxFile(f, r)
				f.Close()
			}
			root.Close()
			if e != nil && !os.IsNotExist(e) {
				return false, e
			}
		}
		err = publishInbox(dst, record, r, validate, hooks)
		return err == nil, err
	case allocating, copying:
		root, e := openStorageDir(dst, filepath.Dir(r.Temp), false)
		if os.IsNotExist(e) {
			return false, clearReceipt(record)
		}
		if e != nil {
			return false, e
		}
		defer root.Close()
		base := filepath.Base(r.Temp)
		info, e := root.Lstat(base)
		if e == nil {
			if r.Phase != copying || !sameInboxInode(info, r) {
				// These phases precede every publication. The unrelated or
				// unidentified temp may not be removed, but a new random
				// staging path is safe and cannot duplicate a publication.
				return false, clearReceipt(record)
			}
			current, e := root.Lstat(base)
			if e != nil || !sameInboxInode(current, r) {
				return false, os.ErrInvalid
			}
			if e = root.Remove(base); e != nil {
				return false, e
			}
			df, e := root.Open(".")
			if e != nil {
				return false, e
			}
			defer df.Close()
			if e = hooks.durableDir(df); e != nil {
				return false, e
			}
		} else if !os.IsNotExist(e) {
			return false, e
		}
		return false, clearReceipt(record)
	}
	return false, os.ErrInvalid
}

// Confirm only exact committed IDs. A paginated listing is not proof of
// absence, so retirement always uses the same generation-bound ACK endpoint.
func retireCommittedReceipts(dir, only string, ack func(string) error) error {
	files, err := os.ReadDir(dir)
	if os.IsNotExist(err) {
		return nil
	}
	if err != nil {
		return err
	}
	var result error
	for _, file := range files {
		if !file.Type().IsRegular() || !validInboxID(file.Name()) || (only != "" && only != file.Name()) {
			continue
		}
		record := receiptPath(dir, file.Name())
		r, e := loadInboxReceipt(record)
		if e != nil {
			result = errors.Join(result, e)
			continue
		}
		if r.Phase != committed {
			continue
		}
		if e = ack(r.ID); e == nil {
			e = clearReceipt(record)
		}
		result = errors.Join(result, e)
	}
	return result
}
