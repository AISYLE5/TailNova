// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"os/exec"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"

	"golang.org/x/sys/unix"
	"tailscale.com/util/cmpver"
	"tailscale.com/version"
)

const corePath = home + "/bin/tailscaled"
const backup = corePath + ".prev"
const guard = home + "/bin/tn-guard"
const stamp = home + "/run/last_update_check"

func wanted() bool {
	v, err := read(home + "/run/daemon.wanted")
	_, off := os.Stat(moduleDir + "/disable")
	return os.IsNotExist(off) && err == nil && (v == "" || v == "running")
}

// Resolve through Bionic only when opening a connection. Keep TLS verification
// and SNI bound to the original URL, including GitHub's asset redirects.
func dialRelease(ctx context.Context, network, address string) (net.Conn, error) {
	host, port, err := net.SplitHostPort(address)
	if err != nil {
		return nil, err
	}
	raw, err := exec.CommandContext(ctx, guard, "resolve", host).Output()
	if err != nil {
		return nil, err
	}
	d := net.Dialer{Timeout: 5 * time.Second}
	for ip := range strings.FieldsSeq(string(raw)) {
		if net.ParseIP(ip) == nil {
			continue
		}
		conn, e := d.DialContext(ctx, network, net.JoinHostPort(ip, port))
		if e == nil {
			return conn, nil
		}
	}
	return nil, errors.New("cannot connect to release host")
}

var releaseClient = http.Client{
	Transport: &http.Transport{
		DialContext:       dialRelease,
		Proxy:             http.ProxyFromEnvironment,
		ForceAttemptHTTP2: true,
		IdleConnTimeout:   15 * time.Second,
	},
	CheckRedirect: func(req *http.Request, via []*http.Request) error {
		if req.URL.Scheme != "https" || req.URL.User != nil || req.URL.Port() != "" || !trustedReleaseHost(req.URL.Hostname()) || len(via) > 8 {
			return errors.New("invalid redirect")
		}
		return nil
	},
}

func trustedReleaseHost(host string) bool {
	switch strings.ToLower(host) {
	case "github.com", "raw.githubusercontent.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com":
		return true
	}
	return false
}

func fetch(ctx context.Context, url string, w io.Writer, limit int64) error {
	req, e := http.NewRequestWithContext(ctx, "GET", url, nil)
	if e != nil {
		return e
	}
	res, e := releaseClient.Do(req)
	if e != nil {
		return e
	}
	defer res.Body.Close()
	if res.StatusCode != 200 {
		return errors.New("bad response")
	}
	n, e := io.Copy(w, io.LimitReader(res.Body, limit+1))
	if e != nil || n == 0 || n > limit {
		return errors.New("invalid response")
	}
	return nil
}

func download(ctx context.Context, f release) error {
	base := "https://github.com/" + repository + "/releases/download/core/"

	archive, e := os.CreateTemp(home+"/tmp", "core-*.tgz")
	if e != nil {
		return e
	}
	defer archive.Close()
	if e = os.Remove(archive.Name()); e != nil {
		return e
	}
	h := sha256.New()
	if fetch(ctx, base+f.Assets.Arm64, io.MultiWriter(archive, h), f.Size) != nil {
		return errors.New("download-failed")
	}
	if sz, err := archive.Stat(); err != nil || sz.Size() != f.Size || hex.EncodeToString(h.Sum(nil)) != f.SHA256 {
		return errors.New("checksum-failed")
	}
	if _, e = archive.Seek(0, 0); e != nil {
		return e
	}
	out, e := os.OpenFile(corePath+".new", os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0755)
	if e != nil {
		return e
	}
	e = unpackCore(archive, out)
	if e = errors.Join(e, out.Chmod(0755), out.Sync(), out.Close()); e != nil {
		return e
	}
	return unix.Setxattr(corePath+".new", "security.selinux", []byte("u:object_r:system_file:s0\x00"), 0)
}

func inspect(ctx context.Context, path string) (string, error) {
	ctx, cancel := context.WithTimeout(ctx, 10*time.Second)
	defer cancel()
	raw, e := exec.CommandContext(ctx, path, "--tailnova-info").Output()
	fields := strings.Fields(string(raw))
	if e != nil || len(fields) != 3 || fields[0] != abi || !releaseVersion.MatchString(fields[1]) {
		return "", errors.New("incompatible core")
	}
	rev, err := strconv.Atoi(fields[2])
	if err != nil || rev < 1 || rev > 999999 {
		return "", errors.New("incompatible revision")
	}
	return fields[1] + "-r" + fields[2], nil
}

func refresh() bool {
	if !wanted() {
		return true
	}
	ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
	defer cancel()
	// The guard waits only for the replacement process's control socket
	// publication. Network connectivity is handled by Tailscale itself.
	return exec.CommandContext(ctx, guard, "service", "refresh").Run() == nil || !wanted()
}

const releaseCache = home + "/latest.release"

func releaseStatus(result document, f release, now int64) bool {
	curRev, _ := strconv.Atoi(coreRevision)
	compared := cmpver.Compare(f.Version, version.Short())
	newer := compared > 0 || compared == 0 && f.Revision > curRev
	earliest, ready := releaseWindow(f.PublishedAtEpoch, now, newer)
	result["available"] = newer
	result["latest"] = f.key()
	result["installAfter"] = earliest
	result["installable"] = ready
	return ready
}

// Status snapshots can be emitted frequently while the UI is open. Reuse
// the validated release record until the updater atomically replaces it.
var lastRelease struct {
	sync.Mutex
	info  os.FileInfo
	drop  release
	valid bool
}

func cachedRelease(result document) {
	lastRelease.Lock()
	defer lastRelease.Unlock()
	info, err := os.Stat(releaseCache)
	if err != nil {
		lastRelease.info = nil
		lastRelease.valid = false
		return
	}
	if lastRelease.info == nil || !os.SameFile(lastRelease.info, info) || lastRelease.info.Size() != info.Size() || !lastRelease.info.ModTime().Equal(info.ModTime()) {
		lastRelease.valid = false
		lastRelease.info = info
		f, e := os.Open(releaseCache)
		if e != nil {
			lastRelease.info = nil
			return
		}
		raw, e := io.ReadAll(io.LimitReader(f, 16385))
		f.Close()
		if e != nil || len(raw) > 16384 {
			return
		}
		parsed, e := parseRelease(raw)
		if e != nil {
			return
		}
		lastRelease.drop = parsed
		lastRelease.valid = true
	}
	if lastRelease.valid {
		releaseStatus(result, lastRelease.drop, time.Now().Unix())
	}
}

// Use a separate process for replacement: the old daemon must be free to exit.
func maintenance(op string, expected []string) (document, error) {
	cur := version.Short() + "-r" + coreRevision
	result := document{"ok": true, "current": cur, "before": cur, "after": cur, "updated": false, "state": "ok-" + cur}
	ctx, cancel := context.WithTimeout(context.Background(), 350*time.Second)
	defer cancel()
	if op != "update-check" && op != "update-status" {
		lock, e := os.OpenFile(home+"/run/update.lock", os.O_CREATE|os.O_WRONLY, 0600)
		if e != nil {
			return nil, e
		}
		defer lock.Close()
		if syscall.Flock(int(lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB) != nil {
			return nil, errors.New("update-busy")
		}
	}
	if op == "rollback" {
		old, e := inspect(ctx, backup)
		if e != nil {
			return nil, errors.New("no-backup")
		}
		if e = os.Rename(backup, corePath); e != nil || !refresh() {
			return nil, errors.New("rollback-failed")
		}
		result["after"] = old
		result["state"] = "rolled-back"
		return result, nil
	}
	if op == "scheduled" && !wanted() {
		return result, nil
	}
	var raw strings.Builder
	feedCtx, stop := context.WithTimeout(ctx, 20*time.Second)
	defer stop()
	if fetch(feedCtx, "https://raw.githubusercontent.com/"+repository+"/main/feeds/android-core-update.json", &raw, 65536) != nil {
		return nil, errors.New("feed-unreachable")
	}
	now := time.Now().Unix()
	f, e := parseRelease([]byte(raw.String()))
	if e != nil {
		if e.Error() == "unpublished" {
			os.Remove(releaseCache)
		}
		if op == "scheduled" && e.Error() == "unpublished" {
			writeSetting(stamp, strconv.FormatInt(now, 10))
		}
		return nil, e
	}
	if old, _ := read(releaseCache); old != strings.TrimSpace(raw.String()) {
		if err := writeSetting(releaseCache, raw.String()); err != nil {
			return nil, err
		}
	}
	ready := releaseStatus(result, f, now)
	if len(expected) > 0 && (op != "update" || len(expected) != 1) {
		return nil, errors.New("invalid command")
	}
	if len(expected) == 1 && expected[0] != f.key() {
		result["changed"] = true
		return result, nil
	}
	result["source"] = "feed"
	if op == "update-check" || op == "update-status" {
		if op == "update-status" {
			result["lastCheck"], _ = read(stamp)
			result["backup"], _ = inspect(ctx, backup)
		}
		return result, nil
	}
	if ready {
		defer os.Remove(corePath + ".new")
		if e = download(ctx, f); e != nil {
			return nil, e
		}
		next, e := inspect(ctx, corePath+".new")
		if e != nil || next != f.key() {
			return nil, errors.New("failed-update")
		}
		if op == "scheduled" && !wanted() {
			return result, nil
		}
		// Hard-link the current inode before atomic replacement. A crash leaves a runnable corePath.
		tmp := backup + ".link"
		if err := os.Remove(tmp); err != nil && !os.IsNotExist(err) {
			return nil, err
		}
		if e = os.Link(corePath, tmp); e != nil {
			return nil, e
		}
		defer os.Remove(tmp)
		if e = os.Rename(tmp, backup); e != nil {
			return nil, e
		}
		if e = os.Rename(corePath+".new", corePath); e != nil {
			return nil, e
		}
		if !refresh() {
			if os.Rename(backup, corePath) != nil || !refresh() {
				return nil, errors.New("rollback-failed")
			}
			return nil, errors.New("rolled-back")
		}
		result["after"] = next
		result["state"] = "ok-" + next
		result["updated"] = true
	}
	writeSetting(stamp, fmt.Sprint(now))
	return result, nil
}
