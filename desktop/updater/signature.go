// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"crypto/ed25519"
	"encoding/base64"
	"encoding/hex"
	"errors"
	"fmt"
	"sort"
	"strings"
)

const coreProtocol = 1

// Release build scripts embed the operator-controlled public key. A local
// development build without that key can run its bundled core, but cannot
// authorize an online core update.
var releasePublicKey string

func feedSigningBytes(f Feed) []byte {
	var b strings.Builder
	fmt.Fprintf(&b, "TailNova/core/desktop/v1\n%s\n%s\n%d\n%d\n", f.Repo, f.Version, f.Revision, f.Protocol)
	keys := make([]string, 0, len(f.Assets))
	for k := range f.Assets {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	for _, k := range keys {
		a := f.Assets[k]
		fmt.Fprintf(&b, "%s\n%d\n%s\n", k, a.Size, a.SHA256)
	}
	return []byte(b.String())
}
func verifyFeed(f Feed) error {
	key, e := hex.DecodeString(releasePublicKey)
	sig, se := base64.StdEncoding.Strict().DecodeString(f.Signature)
	if e != nil || se != nil || len(key) != ed25519.PublicKeySize || len(sig) != ed25519.SignatureSize || !ed25519.Verify(ed25519.PublicKey(key), feedSigningBytes(f), sig) {
		return errors.New("desktop core release signature invalid or release key not configured")
	}
	return nil
}
