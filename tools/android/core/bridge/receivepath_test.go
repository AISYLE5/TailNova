// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestReceiveDirectories(t *testing.T) {
	for _, saved := range []string{"", "/storage/1234-5678/Inbox", downloadsPath + "family/Taildrop", downloadsPath + "Taildrop", downloadsPath + "tailscale"} {
		t.Run(saved, func(t *testing.T) {
			base := t.TempDir()
			storage, err := os.OpenRoot(base)
			if err != nil {
				t.Fatal(err)
			}
			defer storage.Close()
			dir, err := prepareReceiveDir(storage, saved)
			if err != nil {
				t.Fatal(saved, err)
			}
			want := saved
			if want == "" {
				want = defaultReceivePath
			}
			if got := "/storage/" + filepath.ToSlash(dir); got != want {
				t.Fatalf("got %q, want %q", got, want)
			}
			if err := exportFile(storage, dir, "sample.txt", strings.NewReader("ok"), 2); err != nil {
				t.Fatal(err)
			}
			if b, err := os.ReadFile(filepath.Join(base, dir, "sample.txt")); err != nil || string(b) != "ok" {
				t.Fatal(string(b), err)
			}
		})
	}
}

func TestReceiveSettingPreservesDirectoryName(t *testing.T) {
	file := filepath.Join(t.TempDir(), "taildrop.dir")
	if got, err := readReceiveSetting(file); err != nil || got != "" {
		t.Fatal(got, err)
	}
	chosen := downloadsPath + "Folder "
	if err := writeSetting(file, chosen); err != nil {
		t.Fatal(err)
	}
	if got, err := readReceiveSetting(file); err != nil || got != chosen {
		t.Fatal(got, err)
	}
}

func TestReceivePathValidation(t *testing.T) {
	for _, saved := range []string{"", "/storage/", "/storage/../data", "/storage/a/../../data", "/storage/a//b", "/data/local", "/storage/a\nb", "relative"} {
		if _, err := storageRelative(saved); err == nil {
			t.Errorf("accepted invalid receive path %q", saved)
		}
	}
}

func TestUnrelatedDownloadsStayPut(t *testing.T) {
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
