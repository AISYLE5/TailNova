// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

func installRoot() (string, error) {
	exe, e := os.Executable()
	if e != nil {
		return "", e
	}
	return filepath.Dir(filepath.Dir(exe)), nil
}
func validateRoot(root string) error {
	var p [260]uint16
	r, _, _ := syscall.NewLazyDLL("shell32.dll").NewProc("SHGetFolderPathW").Call(0, 0x26, 0, 0, uintptr(unsafe.Pointer(&p[0])))
	if r != 0 || !strings.EqualFold(root, filepath.Join(syscall.UTF16ToString(p[:]), "TailNova")) {
		return errors.New("only the installed Program Files copy may update the TailNova service")
	}
	return nil
}
func lockRoot(root string, _ bool) (func(), error) {
	p, e := syscall.UTF16PtrFromString(filepath.Join(root, ".core-update.lock"))
	if e != nil {
		return nil, e
	}
	h, e := syscall.CreateFile(p, syscall.GENERIC_READ|syscall.GENERIC_WRITE, 0, nil, syscall.OPEN_ALWAYS, syscall.FILE_ATTRIBUTE_NORMAL, 0)
	if e != nil {
		return nil, e
	}
	if _, err := os.Lstat(filepath.Join(root, ".install-transaction", "state.json")); !os.IsNotExist(err) {
		syscall.CloseHandle(h)
		return nil, errors.New("incomplete TailNova setup; rerun the installer first")
	}
	return func() { syscall.CloseHandle(h) }, nil
}

type platformService struct{ root string }

func (s platformService) active() (bool, error) {
	v, e := s.state("private")
	if e != nil {
		return false, e
	}
	if !v.present {
		return false, missingCore
	}
	return v.running, nil
}
func (s platformService) stop() error    { return s.change("private", false) }
func (s platformService) start() error   { return s.change("private", true) }
func (s platformService) healthy() error { return s.check("private") }

func msg(s string, flags uint32) uintptr {
	p, e := syscall.UTF16PtrFromString(s)
	if e != nil {
		return 0
	}
	t, _ := syscall.UTF16PtrFromString("TailNova")
	r, _, _ := syscall.NewLazyDLL("user32.dll").NewProc("MessageBoxW").Call(0, uintptr(unsafe.Pointer(p)), uintptr(unsafe.Pointer(t)), uintptr(flags|0x10000))
	return r
}
func notice(zh bool, s string)        { msg(s, 0x40) }
func question(zh bool, s string) bool { return msg(s, 0x4|0x20|0x100) == 6 }

// Invoke only our exact Program Files launcher with a strictly numeric release.
// ShellExecuteEx provides the UAC prompt and an exit handle without a shell.
func applyGUI(root, key string) error {
	if e := validateRoot(root); e != nil {
		return e
	}
	return elevateInstalled(root, "update --confirmed="+key)
}
func elevateInstalled(root, parameters string) error {
	type shellInfo struct {
		Size, Mask                    uint32
		Wnd                           uintptr
		Verb, File, Params, Directory *uint16
		Show                          int32
		Instance, IDList              uintptr
		Class                         *uint16
		ClassKey                      uintptr
		Hotkey                        uint32
		Icon, Process                 uintptr
	}
	v, _ := syscall.UTF16PtrFromString("runas")
	ex, _ := syscall.UTF16PtrFromString(filepath.Join(root, "bin", "tailnova.exe"))
	args, _ := syscall.UTF16PtrFromString(parameters)
	info := shellInfo{Mask: 0x40 | 0x100, Verb: v, File: ex, Params: args, Show: 0}
	info.Size = uint32(unsafe.Sizeof(info))
	ok, _, err := syscall.NewLazyDLL("shell32.dll").NewProc("ShellExecuteExW").Call(uintptr(unsafe.Pointer(&info)))
	if ok == 0 {
		return err
	}
	h := syscall.Handle(info.Process)
	defer syscall.CloseHandle(h)
	if _, e := syscall.WaitForSingleObject(h, syscall.INFINITE); e != nil {
		return e
	}
	var code uint32
	if e := syscall.GetExitCodeProcess(h, &code); e != nil {
		return e
	}
	if code != 0 {
		return elevatedExit(code)
	}
	return nil
}

func openAppRelease(url string) error {
	file, e := syscall.UTF16PtrFromString(url)
	if e != nil {
		return e
	}
	r, _, last := syscall.NewLazyDLL("shell32.dll").NewProc("ShellExecuteW").Call(0, 0, uintptr(unsafe.Pointer(file)), 0, 0, 1)
	if r <= 32 {
		return fmt.Errorf("ShellExecuteW: %v (%d)", last, r)
	}
	return nil
}

// Ask the installed GUI's read-only SCM selector. Reserved exit codes keep
// crashes or missing files from accidentally authorizing another backend.
func guiBackend(root string) (bool, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, filepath.Join(root, "TailNova.exe"), "--query-backend")
	err := cmd.Run()
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		switch exit.ExitCode() {
		case 10:
			return false, nil
		case 11:
			return true, nil
		}
	}
	return false, errors.New("network service is changing or could not be verified; retry after it has started")
}
func clientFor(root string, args []string) (string, error) {
	private := filepath.Join(root, "core", files()[0])
	// Help and the local version are properties of the bundled CLI.
	if (len(args) == 1 && (args[0] == "--help" || args[0] == "-h")) || (len(args) == 2 && (args[1] == "--help" || args[1] == "-h")) {
		return private, nil
	}
	if len(args) == 0 || len(args) == 1 && args[0] == "version" {
		return private, nil
	}
	shared, e := guiBackend(root)
	if e != nil {
		return "", e
	}
	if !shared {
		return private, nil
	}
	switch args[0] {
	case "status", "ip", "ping", "file", "drive", "netcheck", "whois", "version":
		var pf [260]uint16
		r, _, _ := syscall.NewLazyDLL("shell32.dll").NewProc("SHGetFolderPathW").Call(0, 0x26, 0, 0, uintptr(unsafe.Pointer(&pf[0])))
		if r != 0 {
			return "", errors.New("cannot locate the installed official Tailscale client")
		}
		return filepath.Join(syscall.UTF16ToString(pf[:]), "Tailscale", "tailscale.exe"), nil
	default:
		return "", errors.New("using the official Tailscale service; manage its account and settings with the official Tailscale app or CLI")
	}
}

type elevatedExit uint32

func (e elevatedExit) Error() string {
	return fmt.Sprintf("administrator operation exited with code %d", uint32(e))
}
func elevateSwitch(root, target string) int {
	e := elevateInstalled(root, "--apply-core "+target)
	if e == nil {
		return 0
	}
	var status elevatedExit
	if errors.As(e, &status) {
		return int(status)
	}
	if errors.Is(e, syscall.Errno(1223)) {
		return 7
	}
	return 5
}
func (s platformService) prepare(k string) error {
	id, e := identity(s.root, k)
	if e != nil {
		return e
	}
	return prepareDaemon(s.root, k, filepath.Join(filepath.Dir(id.image), "tailscale.exe"), id.image)
}
func (s platformService) check(k string) error {
	check := func() error {
		off, e := s.state("official")
		if e != nil {
			return e
		}
		priv, e := s.state("private")
		if e != nil {
			return e
		}
		if k == "official" && (!off.running || priv.running || priv.present && priv.startable) || k == "private" && (!priv.running || off.running || off.present && off.startable) {
			return errors.New("active core changed during handoff")
		}
		return nil
	}
	if e := check(); e != nil {
		return e
	}
	if k == "official" {
		id, e := identity(s.root, k)
		if e != nil {
			return e
		}
		if e := officialHealth(filepath.Join(filepath.Dir(id.image), "tailscale.exe"), check); e != nil {
			return e
		}
	} else if e := privateHealth(s.root, check); e != nil {
		return e
	}
	return check()
}

func packageServiceCLI(string, []string) int { return 2 }
