// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
	"encoding/binary"
	"fmt"
	"io"
	"net"
	"net/netip"
	"os"
	"os/exec"
	"strings"
	"syscall"
	"time"

	"tailscale.com/ipn/ipnstate"
)

var tail = netip.MustParsePrefix("100.64.0.0/10")

type binding struct {
	ip    string
	index int
}

func current() binding {
	dev, e := net.InterfaceByName("tailscale0")
	if e != nil || dev.Flags&net.FlagUp == 0 {
		return binding{}
	}
	addrs, _ := dev.Addrs()
	for _, a := range addrs {
		if p, e := netip.ParsePrefix(a.String()); e == nil && tail.Contains(p.Addr()) {
			return binding{p.Addr().String(), dev.Index}
		}
	}
	return binding{}
}
func bind(_, _ string, c syscall.RawConn) error {
	var err error
	if e := c.Control(func(fd uintptr) {
		err = syscall.SetsockoptString(int(fd), syscall.SOL_SOCKET, syscall.SO_BINDTODEVICE, "tailscale0")
	}); e != nil {
		return e
	}
	return err
}
func listen(b binding) net.Listener {
	lc := net.ListenConfig{Control: bind}
	l, e := lc.Listen(context.Background(), "tcp4", b.ip+":"+port)
	if e != nil {
		return nil
	}
	return l
}

type route struct {
	local              binding
	self, peer, remote string
}

func eligible(p *ipnstate.PeerStatus) string {
	if p == nil || !p.Online || !nodeID(string(p.ID)) || p.IsTagged() || p.UserID <= 0 {
		return ""
	}
	for _, ip := range p.TailscaleIPs {
		if tail.Contains(ip) {
			return ip.String()
		}
	}
	return ""
}

func (s *service) resolve(target, source string) route {
	b := current()
	if b.ip == "" {
		return route{}
	}
	st := s.lb.Status()
	if st.BackendState != "Running" || eligible(st.Self) != b.ip {
		return route{}
	}
	var r route
	for _, p := range st.Peer {
		if p == nil || target != "" && target != string(p.ID) {
			continue
		}
		ip := eligible(p)
		if source != "" && ip != source {
			continue
		}
		if r.self != "" || ip == "" || ip == b.ip || p.UserID != st.Self.UserID || p.ID == st.Self.ID || !clipboardPeer(p.OS) {
			return route{}
		}
		r = route{b, fmt.Sprintf("%d:%s", p.UserID, st.Self.ID), fmt.Sprintf("%d:%s", p.UserID, p.ID), ip}
	}
	return r
}

func (s *service) receive(l net.Listener, b binding) {
	for {
		c, e := l.Accept()
		if e != nil {
			return
		}
		s.incoming(c, b)
		c.Close()
	}
}

func (s *service) incoming(c net.Conn, b binding) {
	until := time.Now().Add(12 * time.Second)
	c.SetDeadline(until)
	source := c.RemoteAddr().(*net.TCPAddr).IP.String()
	if !tail.Contains(c.RemoteAddr().(*net.TCPAddr).AddrPort().Addr().Unmap()) {
		return
	}
	r := bufio.NewReader(c)
	h := header(r)
	if !strings.HasPrefix(h, "PUT /clipboard/") {
		return
	}
	rt := s.resolve("", source)
	if rt.local != b || rt.self == "" {
		return
	}
	receiveText(c, r, h, rt.self, b.ip, func(text []byte) bool {
		return rt == s.resolve("", source) && s.write(rt, text, until)
	})
}

// The private stdin/stdout pair is inherited only by the Binder helper.
// It requests fresh authorization before writing and again for a locked refresh.
func (s *service) write(rt route, text []byte, until time.Time) bool {
	ctx, cancel := context.WithCancel(context.Background())
	cmd := binder(ctx, "write")
	in, e := cmd.StdinPipe()
	if e != nil {
		cancel()
		return false
	}
	out, e := cmd.StdoutPipe()
	if e != nil {
		in.Close()
		cancel()
		return false
	}
	if cmd.Start() != nil {
		in.Close()
		out.Close()
		cancel()
		return false
	}
	kill := time.AfterFunc(time.Until(until), cancel)
	handed := false
	defer func() {
		if !handed {
			kill.Stop()
			in.Close()
			cancel()
			cmd.Wait()
		}
	}()
	if binary.Write(in, binary.BigEndian, uint32(len(text))) != nil {
		return false
	}
	if _, e = in.Write(text); e != nil {
		return false
	}
	var msg [1]byte
	if _, e = io.ReadFull(out, msg[:]); e != nil || msg[0] != '?' || rt != s.resolve("", rt.remote) || time.Now().After(until) {
		return false
	}
	if _, e = in.Write([]byte{'Y'}); e != nil {
		return false
	}
	_, e = io.ReadFull(out, msg[:])
	if e != nil || msg[0] != 'Y' || !kill.Stop() {
		return false
	}
	handed = true
	s.refresh.Lock()
	if s.refresh.cancel != nil {
		s.refresh.cancel()
	}
	s.refresh.cancel = cancel
	s.refresh.Unlock()
	go func() {
		defer cancel()
		deadline := time.AfterFunc(125*time.Second, cancel)
		defer deadline.Stop()
		if _, err := io.ReadFull(out, msg[:]); err == nil && msg[0] == '?' && rt == s.resolve("", rt.remote) {
			in.Write([]byte{'Y'})
		}
		in.Close()
		cmd.Wait()
	}()
	return true
}

func (s *service) send(j *job) receipt {
	ctx, cancel := context.WithTimeout(j.ctx, 12*time.Second)
	defer cancel()
	beforeBody := func() receipt {
		if j.ctx.Err() != nil {
			return cancelledReceipt
		}
		return failedReceipt
	}
	if j.ctx.Err() != nil {
		return beforeBody()
	}
	rt := s.resolve(j.target, "")
	if rt.self == "" || binder(ctx, "owner").Run() != nil {
		return beforeBody()
	}
	d := net.Dialer{Control: bind, LocalAddr: &net.TCPAddr{IP: net.ParseIP(rt.local.ip)}}
	c, e := d.DialContext(ctx, "tcp4", rt.remote+":"+port)
	if e != nil {
		return beforeBody()
	}
	defer c.Close()
	stop := context.AfterFunc(ctx, func() { c.Close() })
	defer stop()
	until, _ := ctx.Deadline()
	c.SetDeadline(until)
	return sendText(ctx, c, rt.peer, rt.remote, j.text, func() bool { return rt == s.resolve(j.target, "") })
}

func binder(ctx context.Context, op string) *exec.Cmd {
	cmd := exec.CommandContext(ctx, "/system/bin/app_process", "/system/bin", "--nice-name=tailnova-ipc", "com.aisyle.tailnova.ClipService", op)
	cmd.Env = append(os.Environ(), "CLASSPATH="+home+"/clipboard/bridge.dex")
	return cmd
}
