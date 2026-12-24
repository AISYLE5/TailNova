// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"os"
	"path/filepath"
	"syscall"
	"testing"
	"time"
	"unsafe"
)

func TestSCMIdentity(t *testing.T) {
	root := `C:\Program Files\TailNova`
	private, e := identity(root, "private")
	if e != nil || !private.matches("TailNova networking core", `"C:\Program Files\TailNova\core\tailscaled.exe"`) ||
		private.matches("TailNova networking core", `C:\Program Files\TailNova\core\tailscaled.exe --changed`) ||
		private.matches("Tailscale", private.image) {
		t.Fatal(private, e)
	}
	official, e := identity(root, "official")
	if e != nil || !official.matches("Tailscale", `c:\program files\tailscale\tailscaled.exe`) || official.matches("Tailscale", private.image) {
		t.Fatal(official, e)
	}
	if _, e := identity(root, "arbitrary"); e == nil {
		t.Fatal("accepted other service")
	}
}

func TestSCMConfigText(t *testing.T) {
	buf := make([]byte, 64)
	p := (*uint16)(unsafe.Pointer(&buf[16]))
	v, _ := syscall.UTF16FromString("TailNova")
	copy(unsafe.Slice(p, len(v)), v)
	if text, e := configText(buf, p); e != nil || text != "TailNova" {
		t.Fatal(text, e)
	}
	if _, e := configText(buf, nil); e == nil {
		t.Fatal("accepted foreign pointer")
	}
	bad := (*uint16)(unsafe.Pointer(&buf[62]))
	*bad = 'x'
	if _, e := configText(buf, bad); e == nil {
		t.Fatal("accepted unterminated data")
	}
}

// Opt-in verification of the actual native SCM ABI. Only query; never invoke
// StartService, ControlService or connect to either Tailnet.
func TestInstalledSCMReadOnly(t *testing.T) {
	if os.Getenv("TN_TEST_INSTALLED_SCM") != "1" {
		t.Skip("opt-in read-only SCM probe")
	}
	root := filepath.Join(os.Getenv("ProgramFiles"), "TailNova")
	if e := validateRoot(root); e != nil {
		t.Fatal(e)
	}
	s := platformService{root}
	for _, kind := range []string{"official", "private"} {
		st, e := s.state(kind)
		if e != nil {
			t.Fatal(kind, e)
		}
		t.Logf("%s: present=%v running=%v startable=%v", kind, st.present, st.running, st.startable)
	}
}

func TestSCMControlAcknowledgmentBeforeTransition(t *testing.T) {
	for _, states := range [][]uint32{{serviceRunning, serviceRunning, serviceStopPending, serviceStopped}, {serviceStopped, serviceStartPending, serviceRunning}} {
		i := 0
		got, e := waitSCMState(func() (scmStatus, error) { v := states[i]; i++; return scmStatus{state: v}, nil }, 2*time.Second, states[len(states)-1])
		if e != nil || got.state != states[len(states)-1] || i != len(states) {
			t.Fatalf("premature transition: %v %v %d", got, e, i)
		}
	}
}

func TestOfficialStartupBackup(t *testing.T) {
	s := platformService{t.TempDir()}
	if m, e := s.originalOfficialMode(); e != nil || m != 0 {
		t.Fatal(m, e)
	}
	if e := s.rememberOfficialMode(modeManual); e != nil {
		t.Fatal(e)
	}
	if m, e := s.enableMode("official"); e != nil || m != modeManual {
		t.Fatal(m, e)
	}
	if e := s.rememberOfficialMode(modeManual); e != nil {
		t.Fatal(e)
	}
	if e := s.rememberOfficialMode(modeAutomatic); e == nil {
		t.Fatal("overwrote original startup policy")
	}
	if e := s.finishPolicy("private"); e != nil {
		t.Fatal(e)
	}
	if m, e := s.originalOfficialMode(); e != nil || m != modeManual {
		t.Fatal(m, e)
	}
	if e := s.finishPolicy("official"); e != nil {
		t.Fatal(e)
	}
	if m, e := s.originalOfficialMode(); e != nil || m != 0 {
		t.Fatal(m, e)
	}
}
