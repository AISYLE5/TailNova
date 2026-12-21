// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"fmt"
	"os"
	"strings"
	"testing"
)

func TestReleaseValidation(t *testing.T) {
	const valid = `{"repo":"AISYLE5/TailNova","version":"1.2.3","tag":"v1.2.3-android","assets":{"arm64":"tailscale_1.2.3_arm64.tgz"},"publishedAtEpoch":123}`
	f, err := parseRelease([]byte(valid))
	if err != nil || f.Version != "1.2.3" {
		t.Fatal(f, err)
	}
	for _, field := range []string{"AISYLE5", "v1.", "arm64.tgz", "123", "1.2.3"} {
		if _, e := parseRelease([]byte(strings.Replace(valid, field, "", 1))); e == nil {
			t.Fatal(field)
		}
	}
	if _, err := parseRelease([]byte(`{"repo":"AISYLE5/TailNova","status":"unpublished"}`)); err == nil || err.Error() != "unpublished" {
		t.Fatal(err)
	}
	sum := sha256.Sum256([]byte("data"))
	line := fmt.Sprintf("%x  %s\n", sum, f.Assets.Arm64)
	if err := verifyArchive(sum[:], line, f.Assets.Arm64); err != nil {
		t.Fatal(err)
	}
	for _, bad := range []string{"", line + line, "a" + line, line[:64] + "  other"} {
		if verifyArchive(sum[:], bad, f.Assets.Arm64) == nil {
			t.Fatal(bad)
		}
	}
}

func TestCoreArchive(t *testing.T) {
	for _, names := range [][]string{{"tailscaled"}, {"../tailscaled"}, {"tailscaled", "extra"}} {
		var b, out bytes.Buffer
		z := gzip.NewWriter(&b)
		w := tar.NewWriter(z)
		for _, name := range names {
			if err := w.WriteHeader(&tar.Header{Name: name, Size: 4, Mode: 0755}); err != nil {
				t.Fatal(err)
			}
			w.Write([]byte("core"))
		}
		w.Close()
		z.Close()
		err := unpackCore(&b, &out)
		valid := len(names) == 1 && names[0] == "tailscaled"
		if valid != (err == nil) || valid && out.String() != "core" {
			t.Fatal(names, err)
		}
	}
}

func TestDeliveryCollision(t *testing.T) {
	dst, e := os.OpenRoot(t.TempDir())
	if e != nil {
		t.Fatal(e)
	}
	defer dst.Close()
	for _, content := range []string{"original", "new"} {
		if e := exportFile(dst, ".", "sample.tar.gz", strings.NewReader(content), int64(len(content))); e != nil {
			t.Fatal(e)
		}
	}
	for name, want := range map[string]string{"sample.tar.gz": "original", "sample-1.tar.gz": "new"} {
		data, e := dst.ReadFile(name)
		if e != nil || string(data) != want {
			t.Fatal(name, e)
		}
	}
	if exportFile(dst, ".", "../unsafe", strings.NewReader("a"), 1) == nil {
		t.Fatal("escaped")
	}
	if exportFile(dst, ".", "short", strings.NewReader("a"), 2) == nil {
		t.Fatal("accepted short file")
	}
	if _, e := dst.Stat("short"); !os.IsNotExist(e) {
		t.Fatal("partial file", e)
	}
}
