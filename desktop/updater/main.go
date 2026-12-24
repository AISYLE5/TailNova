// SPDX-License-Identifier: BSD-3-Clause
// Stable launcher/updater: never update this binary from a core release.
package main

import (
	"archive/zip"
	"bytes"
	"context"
	"crypto/sha256"
	"debug/elf"
	"debug/pe"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"tailnova.local/coreupdate/internal/drivebrowse"
	"time"
)

const repo = "AISYLE5/TailNova"
const feedURL = "https://raw.githubusercontent.com/" + repo + "/main/feeds/desktop-core-update.json"
const limit = 192 << 20

var ver = regexp.MustCompile(`^(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})$`)
var hash = regexp.MustCompile(`^[0-9a-f]{64}$`)

type Asset struct {
	Size   int64
	SHA256 string
}
type Feed struct {
	Schema                int
	Repo, Status, Version string
	Revision              int
	Assets                map[string]Asset
}
type Seed struct {
	Lock     struct{ Version string }
	Target   []string
	SHA256   map[string]string
	Revision int
}
type Version struct {
	Version  string
	Revision int
}

func (v Version) valid() bool {
	return ver.MatchString(v.Version) && v.Revision >= 0 && v.Revision <= 999999
}
func (v Version) String() string { return fmt.Sprintf("%s (r%d)", v.Version, v.Revision) }
func (v Version) after(o Version) bool {
	a, b := strings.Split(v.Version, "."), strings.Split(o.Version, ".")
	for i := 0; i < 3; i++ {
		x, _ := strconv.Atoi(a[i])
		y, _ := strconv.Atoi(b[i])
		if x != y {
			return x > y
		}
	}
	return v.Revision > o.Revision
}
func (f Feed) release() (Version, Asset, string, error) {
	v := Version{f.Version, f.Revision}
	k := runtime.GOOS + "-" + runtime.GOARCH
	a, ok := f.Assets[k]
	if f.Schema != 1 || f.Repo != repo {
		return v, a, "", errors.New("unsupported or untrusted desktop feed")
	}
	if f.Status == "unpublished" {
		return v, a, "", nil
	}
	if f.Status != "published" || !v.valid() || f.Revision < 1 || !ok || !hash.MatchString(a.SHA256) || a.Size <= 0 || a.Size > limit {
		return v, a, "", errors.New("invalid desktop core release metadata")
	}
	tag := fmt.Sprintf("desktop-core-v%s-r%d", v.Version, v.Revision)
	return v, a, "https://github.com/" + repo + "/releases/download/" + tag + "/tailnova-core-" + k + ".zip", nil
}
func files() []string {
	if runtime.GOOS == "windows" {
		return []string{"tailscale.exe", "tailscaled.exe", "wintun.dll", "LICENSE", "THIRD-PARTY.md", "WINTUN-LICENSE.txt"}
	}
	return []string{"tailscale", "tailscaled", "LICENSE", "THIRD-PARTY.md"}
}
func loadSeed(dir string) (s Seed, v Version, err error) {
	b, e := os.ReadFile(filepath.Join(dir, "seed.json"))
	if e != nil {
		return s, v, e
	}
	if e = json.Unmarshal(b, &s); e != nil {
		return s, v, e
	}
	v = Version{s.Lock.Version, s.Revision}
	if !v.valid() || len(s.Target) != 2 || s.Target[0] != runtime.GOOS || s.Target[1] != runtime.GOARCH {
		return s, v, errors.New("core seed version or platform mismatch")
	}
	return s, v, nil
}
func machine(file string) error {
	if runtime.GOOS == "windows" {
		x, e := pe.Open(file)
		if e != nil {
			return e
		}
		defer x.Close()
		if (runtime.GOARCH == "amd64" && x.Machine == pe.IMAGE_FILE_MACHINE_AMD64) || (runtime.GOARCH == "arm64" && x.Machine == pe.IMAGE_FILE_MACHINE_ARM64) {
			return nil
		}
	} else {
		x, e := elf.Open(file)
		if e != nil {
			return e
		}
		defer x.Close()
		if x.Class == elf.ELFCLASS64 && x.Data == elf.ELFDATA2LSB && ((runtime.GOARCH == "amd64" && x.Machine == elf.EM_X86_64) || (runtime.GOARCH == "arm64" && x.Machine == elf.EM_AARCH64)) {
			return nil
		}
	}
	return errors.New("incorrect executable architecture")
}
func unpack(zname, dir string, version Version) error {
	z, e := zip.OpenReader(zname)
	if e != nil {
		return e
	}
	defer z.Close()
	allowed := map[string]bool{"seed.json": true}
	for _, s := range files() {
		allowed[s] = true
	}
	sums := map[string]string{}
	var total int64
	for _, f := range z.File {
		n := f.Name
		if !allowed[n] || !f.Mode().IsRegular() || f.UncompressedSize64 > limit || (n == "seed.json" && f.UncompressedSize64 > 65536) {
			return fmt.Errorf("unexpected archive entry: %q", n)
		}
		delete(allowed, n)
		total += int64(f.UncompressedSize64)
		if total > limit {
			return errors.New("archive too large")
		}
		dst := filepath.Join(dir, n)
		mode := os.FileMode(0644)
		if strings.HasPrefix(n, "tailscale") {
			mode = 0755
		}
		w, e := os.OpenFile(dst, os.O_WRONLY|os.O_CREATE|os.O_EXCL, mode)
		if e != nil {
			return e
		}
		r, e := f.Open()
		if e != nil {
			w.Close()
			return e
		}
		h := sha256.New()
		size, e := io.Copy(io.MultiWriter(w, h), io.LimitReader(r, int64(f.UncompressedSize64)+1))
		if e == nil {
			e = w.Sync()
		}
		ce := w.Close()
		r.Close()
		if e != nil {
			return e
		}
		if ce != nil {
			return ce
		}
		if size != int64(f.UncompressedSize64) {
			return errors.New("archive length mismatch")
		}
		sums[n] = hex.EncodeToString(h.Sum(nil))
	}
	if len(allowed) != 0 {
		return errors.New("incomplete core archive")
	}
	s, v, e := loadSeed(dir)
	if e != nil {
		return e
	}
	if v != version || len(s.SHA256) != len(files()) {
		return errors.New("unexpected core version or file set")
	}
	for _, n := range files() {
		if sums[n] != s.SHA256[n] {
			return fmt.Errorf("invalid digest: %s", n)
		}
		if strings.HasPrefix(n, "tailscale") || n == "wintun.dll" {
			if e := machine(filepath.Join(dir, n)); e != nil {
				return e
			}
		}
	}
	// MkdirTemp is private during verification. The installed tree must be readable by normal desktop users.
	return os.Chmod(dir, 0755)
}
func trusted(u *url.URL) bool {
	if u.Scheme != "https" || u.User != nil || u.Port() != "" {
		return false
	}
	switch strings.ToLower(u.Hostname()) {
	case "github.com", "raw.githubusercontent.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com":
		return true
	}
	return false
}

var httpClient = &http.Client{Timeout: 4 * time.Minute, CheckRedirect: func(r *http.Request, via []*http.Request) error {
	if len(via) > 5 || !trusted(r.URL) {
		return errors.New("refusing untrusted release redirect")
	}
	return nil
}}

func fetch(address string, w io.Writer, max int64) (int64, error) {
	req, e := http.NewRequest("GET", address, nil)
	if e != nil || !trusted(req.URL) {
		return 0, errors.New("untrusted release URL")
	}
	resp, e := httpClient.Do(req)
	if e != nil {
		return 0, e
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 {
		return 0, fmt.Errorf("release server: HTTP %d", resp.StatusCode)
	}
	if resp.ContentLength > max {
		return 0, errors.New("download exceeds limit")
	}
	n, e := io.Copy(w, io.LimitReader(resp.Body, max+1))
	if n > max {
		return n, errors.New("download exceeds limit")
	}
	return n, e
}

type Service interface {
	active() (bool, error)
	stop() error
	start() error
	healthy() error
}

func swap(root, stage string, s Service) error {
	cur, old := filepath.Join(root, "core"), filepath.Join(root, ".core-previous")
	if _, e := os.Lstat(old); e == nil {
		return errors.New("unfinished transaction: run tailnova update --recover")
	} else if !os.IsNotExist(e) {
		return e
	}
	live, e := s.active()
	if e != nil {
		return e
	}
	// Include original service state with the backup so recovery never enables a deliberately stopped service.
	marker := filepath.Join(root, ".core-was-running")
	if e = os.WriteFile(marker, []byte(strconv.FormatBool(live)), 0600); e != nil {
		return e
	}
	restart := func(cause error) error {
		if live {
			if x := s.start(); x != nil {
				return fmt.Errorf("%v; restarting previous service failed: %w", cause, x)
			}
		}
		if x := os.Remove(marker); x != nil {
			return errors.Join(cause, x)
		}
		return cause
	}
	if live {
		if e = s.stop(); e != nil {
			return e
		}
	}
	if e = os.Rename(cur, old); e != nil {
		return restart(e)
	}
	if e = os.Rename(stage, cur); e != nil {
		if x := os.Rename(old, cur); x != nil {
			return fmt.Errorf("cannot activate or restore core: %w; use --recover", x)
		}
		return restart(e)
	}
	if live {
		e = s.start()
		if e == nil {
			e = s.healthy()
		}
		if e != nil {
			if x := recoverCore(root, s); x != nil {
				return fmt.Errorf("update failed: %v; rollback failed: %w", e, x)
			}
			return fmt.Errorf("new core failed health check; previous core restored: %w", e)
		}
	}
	// Retire the known-good backup atomically before deleting any member.
	// A power failure during cleanup must never make a partly deleted tree
	// eligible for --recover. The download directory is already private.
	retired := filepath.Join(filepath.Dir(stage), "retired-core")
	if e = os.Rename(old, retired); e != nil {
		return fmt.Errorf("could not retire backup; use --recover: %w", e)
	}
	if e = os.Remove(marker); e != nil {
		return e
	}
	if e = os.RemoveAll(retired); e != nil {
		return fmt.Errorf("core updated; retired-file cleanup failed: %w", e)
	}
	return nil
}
func recoverCore(root string, s Service) error {
	cur, old := filepath.Join(root, "core"), filepath.Join(root, ".core-previous")
	marker := filepath.Join(root, ".core-was-running")
	b, e := os.ReadFile(marker)
	if e != nil {
		return e
	}
	live, e := strconv.ParseBool(string(b))
	if e != nil {
		return e
	}
	if _, e = os.Lstat(old); os.IsNotExist(e) { // May have lost power just after stopping, before renaming the old core.
		if _, _, e = loadSeed(cur); e != nil {
			return e
		}
		if live {
			if e = s.start(); e != nil {
				return e
			}
			if e = s.healthy(); e != nil {
				return e
			}
		}
		return os.Remove(marker)
	} else if e != nil {
		return e
	}
	active, e := s.active()
	if e != nil {
		return e
	}
	if active {
		if e = s.stop(); e != nil {
			return e
		}
	}
	temp, e := os.MkdirTemp(root, ".core-revert-")
	if e != nil {
		return e
	}
	bad := filepath.Join(temp, "failed")
	if e = os.Rename(cur, bad); e != nil && !os.IsNotExist(e) {
		return e
	}
	if e = os.Rename(old, cur); e != nil {
		return e
	}
	if live {
		if e = s.start(); e != nil {
			return e
		}
		if e = s.healthy(); e != nil {
			return e
		}
	}
	if e = os.RemoveAll(temp); e != nil {
		return e
	}
	return os.Remove(marker)
}

// Check the actual LocalAPI, not just a running service or a signed-in
// account. version --daemon also works on a freshly installed logged-out node.
func prepareDaemon(root, target, cli, daemon string) error {
	for _, path := range []string{cli, daemon} {
		if path == "" {
			continue
		}
		if info, e := os.Stat(path); e != nil || !info.Mode().IsRegular() {
			return fmt.Errorf("%w: missing %s", missingCore, path)
		}
	}
	if target == "private" {
		_, _, e := loadSeed(filepath.Join(root, "core"))
		return e
	}
	return nil
}
func daemonVersion(output string, expected string) bool {
	for _, line := range strings.Split(output, "\n") {
		line = strings.TrimSpace(line)
		if !strings.HasPrefix(line, "Daemon: ") {
			continue
		}
		version := strings.TrimSpace(strings.TrimPrefix(line, "Daemon: "))
		if expected != "" {
			return version == expected
		}
		return version != "" && !strings.HasSuffix(version, "-TailNova")
	}
	return false
}
func waitDaemon(cli, expected string, stillSelected func() error) error {
	until := time.Now().Add(35 * time.Second)
	delay := 150 * time.Millisecond
	var last error
	for {
		ctx, cancel := context.WithTimeout(context.Background(), min(time.Until(until), 3*time.Second))
		cmd := exec.CommandContext(ctx, cli, "version", "--daemon")
		out, e := cmd.Output()
		cancel()
		if e == nil && daemonVersion(string(out), expected) {
			return nil
		}
		last = e
		if last == nil {
			last = errors.New("LocalAPI did not identify the requested daemon")
		}
		if time.Now().After(until) {
			return last
		}
		if stillSelected != nil {
			if e := stillSelected(); e != nil {
				return e
			}
		}
		time.Sleep(min(delay, time.Until(until)))
		delay = min(delay*2, time.Second)
	}
}
func privateHealth(root string, stillSelected func() error) error {
	_, expected, e := loadSeed(filepath.Join(root, "core"))
	if e != nil {
		return e
	}
	return waitDaemon(filepath.Join(root, "core", files()[0]), expected.Version+"-TailNova", stillSelected)
}
func officialHealth(cli string, stillSelected func() error) error {
	return waitDaemon(cli, "", stillSelected)
}
func health(root string) error       { return privateHealth(root, nil) }
func update(root, flag string) error { return runUpdate(root, flag, platformService{root}, lockRoot) }

type updateLock func(root string, recovery bool) (func(), error)

func runUpdate(root, flag string, svc Service, acquire updateLock) error {
	if flag == "--help" || flag == "-h" {
		fmt.Println("tailnova update [--check | --recover]\nChecks the TailNova release channel; installs only the private bundled core. Run as administrator / with sudo to apply an update.")
		return nil
	}
	gui := flag == "--ui-zh" || flag == "--ui-en"
	zh := flag == "--ui-zh"
	pin := strings.TrimPrefix(flag, "--confirmed=")
	confirmed := pin != flag
	if flag != "" && flag != "--check" && flag != "--recover" && !gui && !confirmed {
		return errors.New("usage: tailnova update [--check | --recover]")
	}
	if flag == "--recover" {
		unlock, e := acquire(root, true)
		if e != nil {
			return e
		}
		defer unlock()
		return recoverCore(root, svc)
	}
	if _, e := os.Stat(filepath.Join(root, ".core-was-running")); e == nil {
		return errors.New("unfinished service transaction: run tailnova update --recover")
	}
	_, current, e := loadSeed(filepath.Join(root, "core"))
	if e != nil {
		return e
	}
	var buf bytes.Buffer
	if _, e = fetch(feedURL, &buf, 64<<10); e != nil {
		return fmt.Errorf("could not check desktop channel (installed %s): %w", current, e)
	}
	var f Feed
	if e = json.Unmarshal(buf.Bytes(), &f); e != nil {
		return e
	}
	next, a, address, e := f.release()
	if e != nil {
		return e
	}
	key := fmt.Sprintf("%s-r%d", next.Version, next.Revision)
	if confirmed && key != pin {
		return errors.New("the release changed after confirmation; check again")
	}
	if address == "" {
		if gui {
			notice(zh, word(zh, "尚未发布桌面核心。当前版本：", "No desktop release yet. Installed: ")+current.String())
			return nil
		}
		fmt.Printf("Installed: %s. No desktop core has been published.\n", current)
		return nil
	}
	if !next.after(current) {
		if gui {
			notice(zh, word(zh, "没有可用更新。当前版本：", "Up to date. Installed: ")+current.String())
			return nil
		}
		fmt.Printf("Installed: %s; channel: %s. No upgrade needed.\n", current, next)
		return nil
	}
	fmt.Printf("TailNova core: %s -> %s\n", current, next)
	if gui {
		msg := current.String() + " → " + next.String() + "\n\n" + word(zh, "只更新内置核心，并短暂重启 TailNova 网络服务。现在更新？", "Only the bundled core will change. The TailNova network service will briefly restart. Update now?")
		if !question(zh, msg) {
			return nil
		}
		if e = applyGUI(root, key); e != nil {
			return e
		}
		notice(zh, word(zh, "已完成核心更新：", "Core update complete: ")+next.String())
		return nil
	}
	if flag == "--check" {
		return nil
	}
	unlock, e := acquire(root, false)
	if e != nil {
		return fmt.Errorf("cannot acquire update lock (run as administrator / with sudo): %w", e)
	}
	defer unlock()
	if _, e := os.Lstat(filepath.Join(root, ".core-was-running")); e == nil {
		return errors.New("unfinished transaction; use --recover")
	}
	_, current, e = loadSeed(filepath.Join(root, "core"))
	if e != nil {
		return e
	}
	if !next.after(current) {
		return nil
	}
	tmp, e := os.MkdirTemp(root, ".core-download-")
	if e != nil {
		return e
	}
	defer os.RemoveAll(tmp)
	z := filepath.Join(tmp, "download.zip")
	file, e := os.OpenFile(z, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if e != nil {
		return e
	}
	h := sha256.New()
	n, e := fetch(address, io.MultiWriter(h, file), a.Size)
	ce := file.Close()
	if e != nil {
		return e
	}
	if ce != nil {
		return ce
	}
	if n != a.Size || hex.EncodeToString(h.Sum(nil)) != a.SHA256 {
		return errors.New("download verification failed; running core unchanged")
	}
	stage := filepath.Join(tmp, "new")
	if e = os.Mkdir(stage, 0700); e != nil {
		return e
	}
	if e = unpack(z, stage, next); e != nil {
		return e
	}
	if e = swap(root, stage, svc); e != nil {
		return e
	}
	fmt.Println("Installed TailNova core", next)
	return nil
}
func word(zh bool, cn, en string) string {
	if zh {
		return cn
	}
	return en
}
func main() {
	args := os.Args[1:]
	if len(args) > 0 && args[0] == "--tailnova-drive-folders" {
		os.Exit(drivebrowse.Main(args[1:]))
	}
	if len(args) > 0 && args[0] == "--tailnova-gui-app-check" {
		if len(args) != 3 {
			os.Exit(2)
		}
		if e := checkApp(args[1], args[2]); e != nil {
			fmt.Fprintln(os.Stderr, e)
			os.Exit(1)
		}
		return
	}
	root, e := installRoot()
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		os.Exit(1)
	}
	if len(args) > 0 && args[0] == "--package-service" {
		os.Exit(packageServiceCLI(root, args))
	}
	if len(args) > 0 && (args[0] == "--switch-core" || args[0] == "--apply-core") {
		os.Exit(switchCLI(root, args))
	}
	if len(args) > 0 && args[0] == "update" {
		if len(args) > 2 {
			e = errors.New("usage: tailnova update [--check | --recover]")
		} else {
			flag := ""
			if len(args) == 2 {
				flag = args[1]
			}
			if flag != "--help" && flag != "-h" {
				if x := validateRoot(root); x != nil {
					fmt.Fprintln(os.Stderr, x)
					os.Exit(1)
				}
			}
			e = update(root, flag)
			if e != nil && (flag == "--ui-zh" || flag == "--ui-en") {
				zh := flag == "--ui-zh"
				notice(zh, word(zh, "未能完成核心更新。\n", "Core update did not finish.\n")+e.Error())
			}
		}
	} else {
		client, err := clientFor(root, args)
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		cmd := exec.Command(client, args...)
		cmd.Stdin = os.Stdin
		cmd.Stdout = os.Stdout
		cmd.Stderr = os.Stderr
		e = cmd.Run()
		var exit *exec.ExitError
		if errors.As(e, &exit) {
			os.Exit(exit.ExitCode())
		}
	}
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		os.Exit(1)
	}
}
