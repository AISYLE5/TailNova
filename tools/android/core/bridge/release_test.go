// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"strings"
	"testing"
)

func TestReleaseValidation(t *testing.T) {
	var f0 release
	if e := json.Unmarshal([]byte(`{"repo":"AISYLE5/TailNova","version":"1.2.3","revision":1,"size":4,"sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","tag":"core","assets":{"arm64":"tailscale_1.2.3_abi1_r1_arm64.tgz"},"publishedAtEpoch":123}`), &f0); e != nil {
		t.Fatal(e)
	}
	pub, priv, _ := ed25519.GenerateKey(nil)
	old := releasePublicKey
	releasePublicKey = hex.EncodeToString(pub)
	t.Cleanup(func() { releasePublicKey = old })
	f0.Signature = base64.StdEncoding.EncodeToString(ed25519.Sign(priv, f0.signingBytes()))
	raw, _ := json.Marshal(f0)
	valid := string(raw)
	f, err := parseRelease([]byte(valid))
	if err != nil || f.Version != "1.2.3" || f.PublishedAtEpoch != 123 {
		t.Fatalf("parseRelease(valid) = %+v, %v", f, err)
	}
	// Reject an obsolete asset even with a valid signature, and a
	// signature over a current asset under the previous domain.
	wrongAsset, wrongDomain := f0, f0
	wrongAsset.Assets.Arm64 = "tailscale_1.2.3_abi4_r1_arm64.tgz"
	wrongAsset.Signature = base64.StdEncoding.EncodeToString(ed25519.Sign(priv, wrongAsset.signingBytes()))
	wrongDomain.Signature = base64.StdEncoding.EncodeToString(ed25519.Sign(priv, bytes.Replace(wrongDomain.signingBytes(), []byte("/android/v1"), []byte("/android/v4"), 1)))
	for _, wrong := range []release{wrongAsset, wrongDomain} {
		raw, _ := json.Marshal(wrong)
		if _, err := parseRelease(raw); err == nil {
			t.Fatal("accepted obsolete protocol")
		}
	}
	for _, field := range []string{"AISYLE5", "core", "arm64.tgz", "123", "1.2.3"} {
		if _, e := parseRelease([]byte(strings.Replace(valid, field, "", 1))); e == nil {
			t.Fatalf("accepted feed without %q", field)
		}
	}
	for _, stamp := range []string{"0", "100000000000"} {
		if _, e := parseRelease([]byte(strings.Replace(valid, `"PublishedAtEpoch":123`, `"PublishedAtEpoch":`+stamp, 1))); e == nil {
			t.Fatalf("accepted publishedAtEpoch=%s", stamp)
		}
	}
	if _, err := parseRelease([]byte(`{"repo":"AISYLE5/TailNova","status":"unpublished"}`)); err == nil || err.Error() != "unpublished" {
		t.Fatalf("unpublished feed: %v", err)
	}
	sum := sha256.Sum256([]byte("data"))
	line := fmt.Sprintf("%x  %s\n", sum, f.Assets.Arm64)
	if err := verifyArchive(sum[:], line, f.Assets.Arm64); err != nil {
		t.Fatalf("valid manifest rejected: %v", err)
	}
	for _, bad := range []string{"", line + line, "a" + line, line[:64] + "  other"} {
		if verifyArchive(sum[:], bad, f.Assets.Arm64) == nil {
			t.Fatalf("accepted invalid manifest %q", bad)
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
			if _, err := w.Write([]byte("core")); err != nil {
				t.Fatal(err)
			}
		}
		if err := w.Close(); err != nil {
			t.Fatal(err)
		}
		if err := z.Close(); err != nil {
			t.Fatal(err)
		}
		err := unpackCore(&b, &out)
		valid := len(names) == 1 && names[0] == "tailscaled"
		if valid != (err == nil) || valid && out.String() != "core" {
			t.Fatalf("entries %v: err=%v, output=%q", names, err, out.String())
		}
	}
}

func TestReleaseWindow(t *testing.T) {
	for _, age := range []int64{-1, 21599, 21600, 21601} {
		for _, newer := range []bool{true, false} {
			earliest, ready := releaseWindow(100, 100+age, newer)
			if earliest != 21700 || ready != (newer && age >= 21600) {
				t.Fatal(age, newer, earliest, ready)
			}
		}
	}
}
