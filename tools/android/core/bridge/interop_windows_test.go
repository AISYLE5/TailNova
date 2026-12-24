// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"net"
	"os"
	"os/exec"
	"testing"
	"time"
)

func TestWindowsPeer(t *testing.T) {
	exe := os.Getenv("TN_NATIVE_TEST")
	if exe == "" {
		t.Skip("run tests/desktop/windows/test.ps1")
	}
	dir := os.Getenv("TN_NATIVE_DIR")
	if dir == "" {
		t.Fatal("missing fixture directory")
	}
	const phone = "127.0.0.2"
	const pc = "127.0.0.1"
	l, e := net.ListenTCP("tcp4", &net.TCPAddr{IP: net.ParseIP(phone), Port: 43821})
	if e != nil {
		t.Fatalf("listen: %v", e)
	}
	defer l.Close()
	l.SetDeadline(time.Now().Add(12 * time.Second))
	cmd := exec.Command(exe)
	cmd.Dir = dir
	cmd.Stdout = os.Stdout
	cmd.Stderr = os.Stderr
	if e = cmd.Start(); e != nil {
		t.Fatalf("start native fixture: %v", e)
	}
	defer cmd.Process.Kill()
	c, e := l.Accept()
	if e != nil {
		t.Fatalf("accept: %v", e)
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(4 * time.Second))
	if c.RemoteAddr().(*net.TCPAddr).IP.String() != pc {
		t.Fatalf("source = %s, want %s", c.RemoteAddr(), pc)
	}
	r := bufio.NewReader(c)
	receiveText(c, r, header(r), "123:phone", phone, func(text []byte) bool {
		return os.WriteFile(dir+"/result", text, 0600) == nil
	})
	for _, tc := range []struct {
		src, id string
		ok      bool
	}{
		{"127.0.0.3", "123:pc", false}, {phone, "123:other", false}, {phone, "123:pc", true},
	} {
		d := net.Dialer{Timeout: 2 * time.Second, LocalAddr: &net.TCPAddr{IP: net.ParseIP(tc.src)}}
		conn, e := d.Dial("tcp4", pc+":"+port)
		if e != nil {
			t.Fatalf("dial: %v", e)
		}
		conn.SetDeadline(time.Now().Add(4 * time.Second))
		ok := sendText(conn, tc.id, pc, []byte("手机 → Windows\r\n"), func() bool { return true })
		conn.Close()
		if ok != tc.ok {
			t.Fatalf("send from %s as %s: ok=%v, want %v", tc.src, tc.id, ok, tc.ok)
		}
	}
	if e = os.WriteFile(dir+"/finish", []byte("ok"), 0600); e != nil {
		t.Fatal(e)
	}
	if e = cmd.Wait(); e != nil {
		t.Fatalf("native fixture failed: %v", e)
	}
}
