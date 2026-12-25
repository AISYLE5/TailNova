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
	private := identity(root)
	if !private.matches("TailNova networking core", `"C:\Program Files\TailNova\core\tailscaled.exe"`) ||
		private.matches("TailNova networking core", `C:\Program Files\TailNova\core\tailscaled.exe --changed`) ||
		private.matches("Tailscale", private.image) {
		t.Fatal(private)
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
	st, e := s.state()
	if e != nil {
		t.Fatal(e)
	}
	t.Logf("TailNova: present=%v running=%v startable=%v", st.present, st.running, st.startable)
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
