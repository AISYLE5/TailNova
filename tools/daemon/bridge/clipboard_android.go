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
	"os/exec"
	"strconv"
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
		if target != "" && target != string(p.ID) {
			continue
		}
		ip := eligible(p)
		if source != "" && ip != source {
			continue
		}
		if r.self != "" || ip == "" || ip == b.ip || p.UserID != st.Self.UserID || p.ID == st.Self.ID || !strings.EqualFold(p.OS, "windows") {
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
	start := clipPrefix(rt.self, b.ip)
	size, err := strconv.Atoi(strings.TrimSuffix(strings.TrimPrefix(h, start), "\r\n\r\n"))
	if err != nil || size <= 0 || size > limit || h != start+strconv.Itoa(size)+"\r\n\r\n" {
		return
	}
	if _, err = io.WriteString(c, ready); err != nil {
		return
	}
	text := make([]byte, size)
	if _, err = io.ReadFull(r, text); err != nil || r.Buffered() != 0 || !valid(text) || rt != s.resolve("", source) {
		return
	}
	if s.write(rt, text, until) {
		io.WriteString(c, accepted)
	}
}

// The private stdin/stdout pair is inherited only by the Binder helper.
// It requests fresh authorization before writing and again for a locked refresh.
func (s *service) write(rt route, text []byte, until time.Time) bool {
	ctx, cancel := context.WithCancel(context.Background())
	cmd := exec.CommandContext(ctx, home+"/scripts/tailscaled.clipboard", "write")
	in, e := cmd.StdinPipe()
	if e != nil {
		cancel()
		return false
	}
	out, e := cmd.StdoutPipe()
	if e != nil || cmd.Start() != nil {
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

func (s *service) send(j *job) bool {
	ctx, cancel := context.WithTimeout(context.Background(), 12*time.Second)
	defer cancel()
	rt := s.resolve(j.target, "")
	if rt.self == "" || exec.CommandContext(ctx, home+"/scripts/tailscaled.clipboard", "owner").Run() != nil {
		return false
	}
	d := net.Dialer{Control: bind, LocalAddr: &net.TCPAddr{IP: net.ParseIP(rt.local.ip)}}
	c, e := d.DialContext(ctx, "tcp4", rt.remote+":"+port)
	if e != nil {
		return false
	}
	defer c.Close()
	until, _ := ctx.Deadline()
	c.SetDeadline(until)
	r := bufio.NewReader(c)
	if _, e = io.WriteString(c, clipPrefix(rt.peer, rt.remote)+strconv.Itoa(len(j.text))+"\r\n\r\n"); e != nil || header(r) != ready || rt != s.resolve(j.target, "") {
		return false
	}
	_, e = c.Write(j.text)
	return e == nil && header(r) == written
}
