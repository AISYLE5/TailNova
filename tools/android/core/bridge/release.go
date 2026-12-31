// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"archive/tar"
	"bufio"
	"compress/gzip"
	"crypto/ed25519"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

const repository = "AISYLE5/TailNova"
const archiveLimit = 64 << 20

var coreRevision = "1"
var releasePublicKey string

type release struct {
	Repo, Version, Tag, Status string
	PublishedAtEpoch           int64
	Revision                   int
	Size                       int64
	SHA256, Signature          string
	Assets                     struct{ Arm64 string }
}

var releaseVersion = regexp.MustCompile(`^(0|[1-9][0-9]{0,5})(\.(0|[1-9][0-9]{0,5})){2,3}$`)
var releaseDigest = regexp.MustCompile(`^[a-f0-9]{64}$`)

func (f release) key() string { return f.Version + "-r" + strconv.Itoa(f.Revision) }
func (f release) signingBytes() []byte {
	return []byte(fmt.Sprintf("TailNova/core/android/v1\n%s\n%s\n%d\n%d\n%s\n%d\n%s\n", f.Repo, f.Version, f.Revision, f.PublishedAtEpoch, f.Assets.Arm64, f.Size, f.SHA256))
}
func (f release) validSignature() bool {
	key, e := hex.DecodeString(releasePublicKey)
	sig, se := base64.StdEncoding.Strict().DecodeString(f.Signature)
	return e == nil && se == nil && len(key) == ed25519.PublicKeySize && len(sig) == ed25519.SignatureSize && ed25519.Verify(key, f.signingBytes(), sig)
}

func parseRelease(raw []byte) (release, error) {
	var f release
	invalid := errors.New("feed-invalid")
	if json.Unmarshal(raw, &f) != nil || f.Repo != repository {
		return f, invalid
	}
	if f.Status == "unpublished" {
		return f, errors.New("unpublished")
	}
	if !releaseVersion.MatchString(f.Version) || f.Tag != "core" || f.Revision < 1 || f.Revision > 999999 || f.Size <= 0 || f.Size > archiveLimit || !releaseDigest.MatchString(f.SHA256) || f.Assets.Arm64 != fmt.Sprintf("tailscale_%s_abi1_r%d_arm64.tgz", f.Version, f.Revision) || f.PublishedAtEpoch <= 0 || f.PublishedAtEpoch >= 100000000000 || !f.validSignature() {
		return f, invalid
	}
	return f, nil
}

func verifyArchive(digest []byte, sums, name string) error {
	var expected string
	bad := errors.New("checksum-failed")
	for line := range strings.SplitSeq(sums, "\n") {
		fields := strings.Fields(line)
		if len(fields) == 2 && fields[1] == name {
			if expected != "" {
				return bad
			}
			expected = fields[0]
		}
	}
	if len(digest) != 32 || hex.EncodeToString(digest) != expected {
		return bad
	}
	return nil
}

func unpackCore(src io.Reader, dst io.Writer) error {
	buffer := bufio.NewReader(src)
	z, e := gzip.NewReader(buffer)
	if e != nil {
		return e
	}
	defer z.Close()
	z.Multistream(false)
	const tarLimit = (128 << 20) + (1 << 20)
	bounded := &io.LimitedReader{R: z, N: tarLimit}
	tr := tar.NewReader(bounded)
	h, e := tr.Next()
	if e != nil || h.Name != "tailscaled" || h.Typeflag != tar.TypeReg || h.Size <= 0 || h.Size > 128<<20 || h.Mode&0111 == 0 || len(h.PAXRecords) != 0 || tarLimit-bounded.N != 512 {
		return errors.New("invalid core archive")
	}
	if _, e = io.CopyN(dst, tr, h.Size); e != nil {
		return e
	}
	if _, e = tr.Next(); e != io.EOF {
		return errors.New("unexpected archive entry")
	}
	if tarLimit-bounded.N < 512+((h.Size+511)/512)*512+1024 {
		return errors.New("truncated tar end marker")
	}
	// Require only zero padding and no second compressed stream.
	buf := make([]byte, 4096)
	for {
		n, err := bounded.Read(buf)
		for _, b := range buf[:n] {
			if b != 0 {
				return errors.New("unexpected tar padding")
			}
		}
		if err == io.EOF {
			break
		}
		if err != nil {
			return err
		}
	}
	if bounded.N == 0 {
		return errors.New("too much tar padding")
	}
	if _, err := buffer.ReadByte(); err != io.EOF {
		return errors.New("unexpected gzip suffix")
	}
	return nil
}

func writeSetting(path, value string) error {
	return writeAtomic(path, value, false)
}

func writeAtomic(path, value string, durable bool) error {
	f, err := os.CreateTemp(filepath.Dir(path), ".setting-")
	if err != nil {
		return err
	}
	defer os.Remove(f.Name())
	_, err = f.WriteString(value + "\n")
	if durable && err == nil {
		err = f.Sync()
	}
	closeErr := f.Close()
	if err != nil || closeErr != nil {
		return errors.Join(err, closeErr)
	}
	if err = os.Rename(f.Name(), path); err != nil || !durable {
		return err
	}
	return syncDirectory(filepath.Dir(path))
}

func syncDirectory(path string) error {
	dir, err := os.Open(path)
	if err != nil {
		return err
	}
	defer dir.Close()
	return dir.Sync()
}

func releaseWindow(published, now int64, newer bool) (int64, bool) {
	earliest := published + 6*3600
	return earliest, newer && now >= earliest
}
