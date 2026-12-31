// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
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
	v, e := s.state()
	if e != nil {
		return false, e
	}
	if !v.present {
		return false, missingCore
	}
	if conflict, _ := officialSCMConflict(); conflict && !v.running {
		fmt.Fprintln(os.Stderr, officialConflictAdvice)
	}
	return v.running, nil
}
func (s platformService) stop() error { return s.change(false) }

var errObservedConflict = errors.New("official Tailscale became active")

const officialConflictAdvice = "Official Tailscale is active or its status cannot be verified; TailNova remains stopped. Run in elevated PowerShell / 官方 Tailscale 正在运行或状态无法确认，TailNova 保持停止，请在管理员 PowerShell 执行：\nStop-Service -Name Tailscale\nStart-Service -Name TailNovaCore"

func (s platformService) stopForConflict() error {
	// Only the verified private service may be stopped, including if an
	// official activation raced a restart of an older core during recovery.
	if e := s.change(false); e != nil {
		return e
	}
	return fmt.Errorf("%w: %s", errCoreConflict, officialConflictAdvice)
}

func (s platformService) checkConflict() error {
	conflict, e := officialSCMConflict()
	if conflict || e != nil {
		// Fail closed if official SCM status cannot be established. This
		// path succeeds only after verifying our own core actually stopped.
		return s.stopForConflict()
	}
	return nil
}

func (s platformService) start() error {
	if e := s.checkConflict(); e != nil {
		return e
	}
	e := s.change(true)
	if errors.Is(e, errObservedConflict) {
		return s.stopForConflict()
	}
	if errors.Is(e, errCoreStopped) {
		if err := waitDaemonExit(identity(s.root).image); err != nil {
			return err
		}
		return fmt.Errorf("%w: TailNova remains stopped; when safe, run Start-Service -Name TailNovaCore in elevated PowerShell", errCoreStopped)
	}
	if e != nil {
		if x := s.checkConflict(); x != nil {
			return x
		}
		return e
	}
	return s.checkConflict()
}
func (s platformService) healthy() error { return s.check() }

// Keep all application prompts in the installed, native TailNova UI. Run one
// short-lived helper with the same unprivileged token, never a shell or UAC.
// Version/error text travels only through a private inherited stdin pipe.
func msg(zh bool, s string, ask bool) (bool, error) {
	root, err := installRoot()
	if err != nil {
		return false, err
	}
	if err = validateRoot(root); err != nil {
		return false, err
	}
	exe := filepath.Join(root, "TailNova.exe")
	if info, err := os.Lstat(exe); err != nil || !info.Mode().IsRegular() || info.Mode()&os.ModeSymlink != 0 {
		return false, errors.New("installed TailNova prompt is unavailable")
	}
	cmd := updaterPromptCommand(root, zh, s, ask)
	err = cmd.Run()
	if err == nil {
		return promptExit(ask, 0, nil)
	}
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		return promptExit(ask, exit.ExitCode(), err)
	}
	return promptExit(ask, -1, err)
}

func updaterPromptCommand(root string, zh bool, s string, ask bool) *exec.Cmd {
	flag, lang := "--updater-prompt-info", "en"
	if ask {
		flag = "--updater-prompt-confirm"
	}
	if zh {
		lang = "zh"
	}
	cmd := exec.Command(filepath.Join(root, "TailNova.exe"), flag, lang)
	cmd.Dir = root
	cmd.Stdin = strings.NewReader(s)
	return cmd
}
func promptExit(ask bool, code int, err error) (bool, error) {
	if code == 0 && err == nil {
		return true, nil
	}
	if ask && code == 1 {
		return false, nil
	} // explicit safe cancellation
	if err == nil {
		err = fmt.Errorf("prompt exited with code %d", code)
	}
	return false, fmt.Errorf("could not display the native update prompt: %w", err)
}

func notice(zh bool, s string) {
	if _, err := msg(zh, s, false); err != nil {
		fmt.Fprintln(os.Stderr, err)
		// GUI-only branch; the APP watches this specific child exit code.
		os.Exit(3)
	}
}
func question(zh bool, s string) bool {
	yes, err := msg(zh, s, true)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(3) // never treat a display failure as approval
	}
	return yes
}

// Invoke only our exact Program Files launcher with a strictly numeric release.
// ShellExecuteEx provides the UAC prompt and an exit handle without a shell.
func applyGUI(root, key string) error {
	if e := validateRoot(root); e != nil {
		return e
	}
	if e := elevateInstalled(root, "update --confirmed="+key); e != nil {
		return e
	}
	if conflict, _ := officialSCMConflict(); conflict {
		lang, _, _ := syscall.NewLazyDLL("kernel32.dll").NewProc("GetUserDefaultUILanguage").Call()
		notice(lang&0x3ff == 4, officialConflictAdvice)
	}
	return nil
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

func clientFor(root string, _ []string) (string, error) {
	return filepath.Join(root, "core", files()[0]), nil
}

type elevatedExit uint32

func (e elevatedExit) Error() string {
	return fmt.Sprintf("administrator operation exited with code %d", uint32(e))
}
func (s platformService) check() error {
	check := func() error {
		if e := s.checkConflict(); e != nil {
			return e
		}
		st, e := s.state()
		if e != nil {
			return e
		}
		if !st.running {
			if e := s.checkConflict(); e != nil {
				return e
			}
			if clean, err := s.stoppedCleanly(); err != nil {
				return err
			} else if clean {
				return fmt.Errorf("%w: TailNova remains stopped; when safe, run Start-Service -Name TailNovaCore in elevated PowerShell", errCoreStopped)
			}
			return errors.New("TailNova core is not running")
		}
		return nil
	}
	if e := check(); e != nil {
		return e
	}
	if e := privateHealth(s.root, check); e != nil {
		return e
	}
	return check()
}

func packageServiceCLI(string, []string) int { return 2 }
