// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"archive/tar"
	"compress/gzip"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

const repository = "AISYLE5/TailNova"
const archiveLimit = 64 << 20

type release struct {
	Repo, Version, Tag, Status string
	PublishedAtEpoch           int64
	Assets                     struct{ Arm64 string }
}

func parseRelease(raw []byte) (release, error) {
	var f release
	invalid := errors.New("feed-invalid")
	if json.Unmarshal(raw, &f) != nil || !strings.EqualFold(f.Repo, repository) {
		return f, invalid
	}
	if f.Status == "unpublished" {
		return f, errors.New("unpublished")
	}
	if ok, _ := regexp.MatchString(`^[0-9]+(\.[0-9]+){2,3}$`, f.Version); !ok || f.Tag != "v"+f.Version+"-android" || f.Assets.Arm64 != "tailscale_"+f.Version+"_arm64.tgz" || f.PublishedAtEpoch <= 0 || f.PublishedAtEpoch >= 100000000000 {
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
	z, e := gzip.NewReader(src)
	if e != nil {
		return e
	}
	defer z.Close()
	tr := tar.NewReader(z)
	h, e := tr.Next()
	if e != nil || h.Name != "tailscaled" || h.Typeflag != tar.TypeReg || h.Size <= 0 || h.Size > 128<<20 {
		return errors.New("invalid core archive")
	}
	if _, e = io.CopyN(dst, tr, h.Size); e != nil {
		return e
	}
	if _, e = tr.Next(); e != io.EOF {
		return errors.New("unexpected archive entry")
	}
	return nil
}

func writeSetting(path, value string) error {
	f, err := os.CreateTemp(filepath.Dir(path), ".setting-")
	if err != nil {
		return err
	}
	defer os.Remove(f.Name())
	_, err = f.WriteString(value + "\n")
	closeErr := f.Close()
	if err != nil || closeErr != nil {
		return errors.Join(err, closeErr)
	}
	return os.Rename(f.Name(), path)
}
