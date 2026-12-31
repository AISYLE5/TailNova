// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"os"
	"path/filepath"
	"testing"
)

func receiveStorage(t *testing.T) (*os.Root, string) {
	t.Helper()
	base := t.TempDir()
	for _, vol := range []string{"emulated/0", "1234-5678"} {
		if err := os.MkdirAll(filepath.Join(base, vol), 0755); err != nil {
			t.Fatal(err)
		}
	}
	root, err := os.OpenRoot(base)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { root.Close() })
	return root, base
}

func TestReceiveDirectories(t *testing.T) {
	for _, saved := range []string{"", "/storage/1234-5678/Inbox", downloadsPath + "family/Taildrop"} {
		t.Run(saved, func(t *testing.T) {
			storage, base := receiveStorage(t)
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
			if err := storage.WriteFile(filepath.Join(dir, "sample.txt"), []byte("ok"), 0600); err != nil {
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
	for _, saved := range []string{"", "/storage/", "/storage/../data", "/storage/a/../../data", "/storage/a//b", "/data/local", "/storage/a\nb", "relative", "/storage/emulated/10/Download/Inbox", "/storage/emulated/0/Android/data/app/files", "/storage/1234-5678/Android/data/app/files"} {
		if _, err := storageRelative(saved); err == nil {
			t.Errorf("accepted invalid receive path %q", saved)
		}
	}
}

func TestUnrelatedDownloadsStayPut(t *testing.T) {
	storage, base := receiveStorage(t)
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
	if err = storage.WriteFile(filepath.Join(dir, "new.txt"), []byte("new"), 0600); err != nil {
		t.Fatal(err)
	}
	for _, folder := range []string{"Taildrop", "tailscale", "TailNova"} {
		b, err := os.ReadFile(filepath.Join(base, "emulated", "0", "Download", folder, "keep.txt"))
		if err != nil || string(b) != folder {
			t.Fatal(folder, err)
		}
	}
}

func TestReceivePathNoSymlinksOrMissingVolume(t *testing.T) {
	base := t.TempDir()
	if err := os.MkdirAll(filepath.Join(base, "emulated/0/Android/data/app"), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("Android/data/app", filepath.Join(base, "emulated/0/Downloads")); err != nil {
		t.Fatal(err)
	}
	root, err := os.OpenRoot(base)
	if err != nil {
		t.Fatal(err)
	}
	defer root.Close()
	for _, name := range []string{"/storage/emulated/0/Downloads/inbox", "/storage/1234-5678/Inbox"} {
		if _, err = prepareReceiveDir(root, name); err == nil {
			t.Fatalf("unsafe path accepted: %s", name)
		}
	}
	if _, err = os.Stat(filepath.Join(base, "emulated/0/Android/data/app/inbox")); !os.IsNotExist(err) {
		t.Fatal(err)
	}
	if _, err = os.Stat(filepath.Join(base, "1234-5678")); !os.IsNotExist(err) {
		t.Fatal(err)
	}
}
