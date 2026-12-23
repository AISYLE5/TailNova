// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestReceiveDirectories(t *testing.T) {
	for _, saved := range []string{"", downloadsPath + "Taildrop", downloadsPath + "tailscale"} {
		base := t.TempDir()
		storage, err := os.OpenRoot(base)
		if err != nil {
			t.Fatal(err)
		}
		dir, err := prepareReceiveDir(storage, saved)
		if err != nil {
			t.Fatal(saved, err)
		}
		if err = exportFile(storage, dir, "sample.txt", strings.NewReader("ok"), 2); err != nil {
			t.Fatal(err)
		}
		storage.Close()
		p := filepath.Join(base, "emulated", "0", "Download")
		files, err := os.ReadDir(p)
		if err != nil || len(files) != 1 || files[0].Name() != "TailNova" {
			t.Fatal(saved, files, err)
		}
		if b, err := os.ReadFile(filepath.Join(p, "TailNova", "sample.txt")); err != nil || string(b) != "ok" {
			t.Fatal(err)
		}
	}
	for _, custom := range []string{"/storage/1234-5678/Inbox", downloadsPath + "family/Taildrop", downloadsPath + "Taildrop"} {
		if got := receivePath(explicitReceivePath(custom)); got != custom {
			t.Errorf("custom folder: got %q, want %q", got, custom)
		}
	}
}

func TestRestoreExistingChoiceNeverCreates(t *testing.T) {
	base := t.TempDir()
	r, err := os.OpenRoot(base)
	if err != nil {
		t.Fatal(err)
	}
	defer r.Close()
	p := downloadsPath + "Taildrop"
	d := strings.TrimPrefix(p, "/storage/")
	if canRestoreChoice(r, p, p) {
		t.Fatal("restored a missing folder")
	}
	if _, err := r.Stat(d); !os.IsNotExist(err) {
		t.Fatal("created a legacy folder", err)
	}
	if err = r.MkdirAll(d, 0755); err != nil {
		t.Fatal(err)
	}
	if !canRestoreChoice(r, p, p) || !canRestoreChoice(r, explicitReceivePath(p), p) || canRestoreChoice(r, defaultReceivePath, p) {
		t.Fatal("restore did not respect saved selection")
	}
}

func TestOlderDownloadsStayPut(t *testing.T) {
	base := t.TempDir()
	storage, err := os.OpenRoot(base)
	if err != nil {
		t.Fatal(err)
	}
	defer storage.Close()
	for _, folder := range []string{"Taildrop", "tailscale", "TailNova"} {
		dir := filepath.Join(base, "emulated", "0", "Download", folder)
		if err := os.MkdirAll(dir, 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(dir, "keep.txt"), []byte(folder), 0644); err != nil {
			t.Fatal(err)
		}
	}
	dir, err := prepareReceiveDir(storage, "/storage/1234-5678/Inbox")
	if err != nil {
		t.Fatal(err)
	}
	if err = exportFile(storage, dir, "new.txt", strings.NewReader("new"), 3); err != nil {
		t.Fatal(err)
	}
	for _, folder := range []string{"Taildrop", "tailscale", "TailNova"} {
		b, err := os.ReadFile(filepath.Join(base, "emulated", "0", "Download", folder, "keep.txt"))
		if err != nil || string(b) != folder {
			t.Fatal(folder, err)
		}
	}
}
