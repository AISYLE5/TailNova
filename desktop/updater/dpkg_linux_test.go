// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func TestDpkgLockBlocksRealDpkgUntilReleased(t *testing.T) {
	deb, e := exec.LookPath("dpkg")
	if e != nil {
		t.Skip("requires dpkg")
	}
	root := t.TempDir()
	db := filepath.Join(root, "var/lib/dpkg")
	for _, d := range []string{"updates", "info", "triggers"} {
		if e := os.MkdirAll(filepath.Join(db, d), 0755); e != nil {
			t.Fatal(e)
		}
	}
	lock := filepath.Join(db, "lock")
	for _, f := range []string{lock, filepath.Join(db, "status"), filepath.Join(db, "available")} {
		if e := os.WriteFile(f, nil, 0600); e != nil {
			t.Fatal(e)
		}
	}
	invoke := func() (string, error) {
		c := exec.Command(deb, "--root="+root, "--admindir="+db, "--force-not-root", "--log=/dev/null", "--configure", "--pending")
		c.Env = append(os.Environ(), "LC_ALL=C")
		out, e := c.CombinedOutput()
		return string(out), e
	}
	unlock, e := lockDpkg(lock)
	if e != nil {
		t.Fatal(e)
	}
	out, busy := invoke()
	unlock()
	if busy == nil || !strings.Contains(strings.ToLower(out), "lock") {
		t.Fatalf("dpkg was not excluded: %q %v", out, busy)
	}
	if out, e := invoke(); e != nil {
		t.Fatalf("dpkg did not resume: %q %v", out, e)
	}
	if _, e := os.Stat(lock); e != nil {
		t.Fatal("dpkg lock removed:", e)
	}
}

func TestPackageHooksRefuseUnfinishedCore(t *testing.T) {
	hook := filepath.Join("..", "linux", "package-prepare")
	root := t.TempDir()
	base := filepath.Join(root, "usr/lib/tailnova")
	if e := os.MkdirAll(base, 0755); e != nil {
		t.Fatal(e)
	}
	for _, marker := range []string{".core-was-running", ".core-previous"} {
		p := filepath.Join(base, marker)
		if e := os.WriteFile(p, nil, 0600); e != nil {
			t.Fatal(e)
		}
		for _, op := range []string{"install", "upgrade", "remove"} {
			c := exec.Command("/bin/sh", hook, op)
			c.Env = append(os.Environ(), "DPKG_ROOT="+root)
			out, e := c.CombinedOutput()
			if e == nil || !strings.Contains(string(out), "--recover") {
				t.Fatalf("%s %s: %s %v", marker, op, out, e)
			}
		}
		if e := os.Remove(p); e != nil {
			t.Fatal(e)
		}
	}
	c := exec.Command("/bin/sh", hook, "install")
	c.Env = append(os.Environ(), "DPKG_ROOT="+root)
	if out, e := c.CombinedOutput(); e != nil {
		t.Fatalf("fresh install: %s %v", out, e)
	}
}

// Offline package installation emits no service-related text on success. Use a
// private root and fake systemctl so this test never contacts the host manager.
func TestPackageOfflinePostinstSilent(t *testing.T) {
	root := t.TempDir()
	bin := filepath.Join(root, "bin")
	if err := os.Mkdir(bin, 0700); err != nil {
		t.Fatal(err)
	}
	fake := "#!/bin/sh\nset -eu\ntest \"$#\" = 3\ntest \"$1\" = \"--root=$DPKG_ROOT\"\ntest \"$2\" = enable\ntest \"$3\" = tailnova-core.service\nprintf 'created boot link\\n'\nprintf 'fixture service diagnostic\\n' >&2\nexit \"$TN_TEST_EXIT\"\n"
	if err := os.WriteFile(filepath.Join(bin, "systemctl"), []byte(fake), 0700); err != nil {
		t.Fatal(err)
	}
	for _, status := range []string{"0", "9"} {
		cmd := exec.Command("/bin/sh", filepath.Join("..", "linux", "postinst"), "configure")
		cmd.Env = append(os.Environ(), "PATH="+bin, "DPKG_ROOT="+root, "TN_TEST_EXIT="+status)
		out, err := cmd.CombinedOutput()
		if status == "0" {
			if err != nil || len(out) != 0 {
				t.Fatalf("successful offline package leaked output: %q %v", out, err)
			}
		} else if exit, ok := err.(*exec.ExitError); !ok || exit.ExitCode() != 9 || !strings.Contains(string(out), "fixture service diagnostic") {
			t.Fatalf("offline package failure lost diagnostic/exit code: %q %v", out, err)
		}
	}
}
