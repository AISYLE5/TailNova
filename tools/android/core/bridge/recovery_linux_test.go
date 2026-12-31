// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"unicode/utf8"
)

func inboxFixture(t testing.TB) (*os.Root, string, waitingDelivery) {
	t.Helper()
	root, e := os.OpenRoot(t.TempDir())
	if e != nil {
		t.Fatal(e)
	}
	t.Cleanup(func() { root.Close() })
	item := waitingDelivery{Name: "report.txt", Size: 4, ID: strings.Repeat("a", 64)}
	return root, receiptPath(t.TempDir(), item.ID), item
}
func permitInbox() error { return nil }

var crashInbox = errors.New("simulated crash")

func crashStage(t *testing.T, root *os.Root, record string, item waitingDelivery, phase, data string) {
	t.Helper()
	err := stageInbox(root, ".", item, strings.NewReader(data), record, permitInbox, inboxHooks{after: func(at string) error {
		if at == phase {
			return crashInbox
		}
		return nil
	}})
	if !errors.Is(err, crashInbox) {
		t.Fatal(err)
	}
}

func TestInboxCrashRecovery(t *testing.T) {
	for _, phase := range []string{allocating, copying, prepared, "published", "directory-synced", committed} {
		t.Run(phase, func(t *testing.T) {
			root, record, item := inboxFixture(t)
			crashStage(t, root, record, item, phase, "data")
			done, err := recoverInbox(root, record, item, permitInbox, inboxHooks{})
			if err != nil {
				t.Fatal(err)
			}
			if phase == allocating || phase == copying {
				if done {
					t.Fatal("premature acknowledgement")
				}
				if _, err = os.Stat(record); !os.IsNotExist(err) {
					t.Fatal("stale partial receipt", err)
				}
				if err = stageInbox(root, ".", item, strings.NewReader("data"), record, permitInbox, inboxHooks{}); err != nil {
					t.Fatal(err)
				}
				done, err = recoverInbox(root, record, item, permitInbox, inboxHooks{})
			}
			if !done || err != nil {
				t.Fatal(done, err)
			}
			got, err := root.ReadFile(item.Name)
			if err != nil || string(got) != "data" {
				t.Fatal(string(got), err)
			}
			entries, err := os.ReadDir(root.Name())
			if err != nil || len(entries) != 1 {
				t.Fatal(entries, err)
			}
			// Simulate an acknowledgement response being lost after publication.
			done, err = recoverInbox(root, record, item, permitInbox, inboxHooks{})
			if !done || err != nil {
				t.Fatal("ACK retry", done, err)
			}
			if err = clearReceipt(record); err != nil {
				t.Fatal(err)
			}
		})
	}
}

func TestInboxCrashBetweenCreateAndIdentity(t *testing.T) {
	root, record, item := inboxFixture(t)
	crashStage(t, root, record, item, "created", "data")
	r, err := loadInboxReceipt(record)
	if err != nil || r.Phase != allocating {
		t.Fatal(r, err)
	}
	done, err := recoverInbox(root, record, item, permitInbox, inboxHooks{})
	if done || err != nil {
		t.Fatal(done, err)
	}
	if _, err := root.Stat(r.Temp); err != nil {
		t.Fatal("unknown temp must be preserved", err)
	}
	if err := stageInbox(root, ".", item, strings.NewReader("data"), record, permitInbox, inboxHooks{}); err != nil {
		t.Fatal(err)
	}
	if got, err := root.ReadFile(item.Name); err != nil || string(got) != "data" {
		t.Fatal(string(got), err)
	}
}

func TestInboxLinkFallbackRecovery(t *testing.T) {
	root, record, item := inboxFixture(t)
	err := stageInbox(root, ".", item, strings.NewReader("data"), record, permitInbox, inboxHooks{
		publish: func(_ *os.File, r *os.Root, tmp, final string) error { return r.Link(tmp, final) },
		after: func(at string) error {
			if at == "published" {
				return crashInbox
			}
			return nil
		},
	})
	if !errors.Is(err, crashInbox) {
		t.Fatal(err)
	}
	r, err := loadInboxReceipt(record)
	if err != nil {
		t.Fatal(err)
	}
	if _, err = root.Stat(r.Temp); err != nil {
		t.Fatal(err)
	}
	done, err := recoverInbox(root, record, item, permitInbox, inboxHooks{})
	if !done || err != nil {
		t.Fatal(done, err)
	}
	if _, err = root.Stat(r.Temp); !os.IsNotExist(err) {
		t.Fatal("extra temporary link", err)
	}
	if got, err := root.ReadFile(item.Name); err != nil || string(got) != "data" {
		t.Fatal(string(got), err)
	}
}

func TestInboxUnknownIdentityPreserved(t *testing.T) {
	for _, replace := range []string{"copying", "published"} {
		t.Run(replace, func(t *testing.T) {
			root, record, item := inboxFixture(t)
			crashStage(t, root, record, item, replace, "data")
			r, err := loadInboxReceipt(record)
			if err != nil {
				t.Fatal(err)
			}
			name := r.Temp
			if replace == "published" {
				name = r.Target
			}
			// Move the original inode away, then place unrelated data at the
			// same name. Keeping the original alive prevents inode reuse.
			if err = root.Rename(name, "moved-away"); err != nil {
				t.Fatal(err)
			}
			if err = root.WriteFile(name, []byte("other"), 0600); err != nil {
				t.Fatal(err)
			}
			done, err := recoverInbox(root, record, item, permitInbox, inboxHooks{})
			if done || (replace == "published" && err == nil) || (replace == "copying" && err != nil) {
				t.Fatal("unsafe acknowledgment or prepublication recovery", done, err)
			}
			for file, expected := range map[string]string{name: "other", "moved-away": map[string]string{"copying": "", "published": "data"}[replace]} {
				b, e := root.ReadFile(file)
				if e != nil || string(b) != expected {
					t.Fatal(file, string(b), e)
				}
			}
			if _, err = os.Stat(record); replace == "published" && err != nil {
				t.Fatal("ambiguous publication journal lost", err)
			} else if replace == "copying" && !os.IsNotExist(err) {
				t.Fatal("prepublication record not retired", err)
			}
		})
	}
}

func TestInboxDurabilityAndScope(t *testing.T) {
	root, record, item := inboxFixture(t)
	syncs := 0
	hooks := inboxHooks{syncDir: func(f *os.File) error {
		syncs++
		if syncs == 2 {
			return crashInbox
		}
		return syncInboxDir(f)
	}}
	err := stageInbox(root, ".", item, strings.NewReader("data"), record, permitInbox, hooks)
	if !errors.Is(err, crashInbox) {
		t.Fatal(err)
	}
	r, err := loadInboxReceipt(record)
	if err != nil || r.Phase != prepared {
		t.Fatal(r, err)
	}
	done, err := recoverInbox(root, record, item, func() error { return os.ErrPermission }, inboxHooks{})
	if done || !errors.Is(err, os.ErrPermission) {
		t.Fatal(done, err)
	}
	done, err = recoverInbox(root, record, item, permitInbox, inboxHooks{})
	if !done || err != nil {
		t.Fatal(done, err)
	}
	// A committed local copy is authoritative even if the user moved it.
	if err = root.Rename(item.Name, "renamed-by-user"); err != nil {
		t.Fatal(err)
	}
	done, err = recoverInbox(root, record, item, permitInbox, inboxHooks{})
	if !done || err != nil {
		t.Fatal(done, err)
	}
}

func TestInboxGenerationAndCollision(t *testing.T) {
	root, record, old := inboxFixture(t)
	if err := stageInbox(root, ".", old, strings.NewReader("old!"), record, permitInbox, inboxHooks{}); err != nil {
		t.Fatal(err)
	}
	newItem := old
	newItem.ID = strings.Repeat("b", 64)
	newRecord := receiptPath(filepath.Dir(record), newItem.ID)
	if err := stageInbox(root, ".", newItem, strings.NewReader("new!"), newRecord, permitInbox, inboxHooks{}); err != nil {
		t.Fatal(err)
	}
	if err := retireCommittedReceipts(filepath.Dir(record), old.ID, func(id string) error {
		if id != old.ID {
			t.Fatalf("unexpected ACK %q", id)
		}
		return nil
	}); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(record); !os.IsNotExist(err) {
		t.Fatal("old ACK not retired", err)
	}
	if _, err := os.Stat(newRecord); err != nil {
		t.Fatal("new generation removed", err)
	}
	for name, want := range map[string]string{old.Name: "old!", "report (1).txt": "new!"} {
		data, err := root.ReadFile(name)
		if err != nil || string(data) != want {
			t.Fatal(name, string(data), err)
		}
	}
	if done, err := recoverInbox(root, newRecord, old, permitInbox, inboxHooks{}); done || err == nil {
		t.Fatal("cross generation recovery")
	}
}

func TestInboxCollisionCrash(t *testing.T) {
	root, record, item := inboxFixture(t)
	for i := 0; i < 10; i++ {
		if err := root.WriteFile(numbered(item.Name, i), []byte("old"), 0600); err != nil {
			t.Fatal(err)
		}
	}
	crashStage(t, root, record, item, "published", "data")
	r, err := loadInboxReceipt(record)
	if err != nil || r.Target != "report (10).txt" || r.Phase != prepared {
		t.Fatal(r, err)
	}
	if done, err := recoverInbox(root, record, item, permitInbox, inboxHooks{}); !done || err != nil {
		t.Fatal(done, err)
	}
	if got, err := root.ReadFile(r.Target); err != nil || string(got) != "data" {
		t.Fatal(string(got), err)
	}
}

func TestLongConflictNames(t *testing.T) {
	for _, ext := range []string{".zip", ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst"} {
		name := strings.Repeat("文", (255-len(ext))/3) + ext
		got := numbered(name, 1000)
		if len(got) > 255 || !utf8.ValidString(got) || !strings.HasSuffix(got, " (1000)"+ext) {
			t.Fatal(got)
		}
	}
}
func BenchmarkSmallDelivery(b *testing.B) {
	root, record, item := inboxFixture(b)
	dir := filepath.Dir(record)
	payload := strings.Repeat("x", 1024)
	b.SetBytes(int64(len(payload)))
	for i := 0; b.Loop(); i++ {
		item.ID = fmt.Sprintf("%064x", i+1)
		item.Name = fmt.Sprintf("%d.txt", i)
		item.Size = int64(len(payload))
		record = receiptPath(dir, item.ID)
		if err := stageInbox(root, ".", item, strings.NewReader(payload), record, permitInbox, inboxHooks{}); err != nil {
			b.Fatal(err)
		}
		if err := clearReceipt(record); err != nil {
			b.Fatal(err)
		}
	}
}

func TestInboxRejectShortAndExtra(t *testing.T) {
	for _, data := range []string{"x", "extra"} {
		dst, record, item := inboxFixture(t)
		item.Size = 2
		if err := stageInbox(dst, ".", item, strings.NewReader(data), record, permitInbox, inboxHooks{}); err == nil {
			t.Fatal("accepted incorrect size", data)
		}
		if _, err := dst.Stat(item.Name); !os.IsNotExist(err) {
			t.Fatal("partial published", err)
		}
	}
}

func TestInboxRejectSameInodeTamper(t *testing.T) {
	for _, phase := range []string{prepared, "published"} {
		t.Run(phase, func(t *testing.T) {
			root, record, item := inboxFixture(t)
			crashStage(t, root, record, item, phase, "GOOD")
			r, err := loadInboxReceipt(record)
			if err != nil {
				t.Fatal(err)
			}
			name := r.Temp
			if phase == "published" {
				name = r.Target
			}
			if err = root.WriteFile(name, []byte("EVIL"), 0664); err != nil {
				t.Fatal(err)
			}
			done, err := recoverInbox(root, record, item, permitInbox, inboxHooks{})
			if done || err == nil {
				t.Fatal(done, err)
			}
		})
	}
}
