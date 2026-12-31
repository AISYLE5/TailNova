// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
	"encoding/binary"
	"io"
	"net"
	"net/netip"
	"os"
	"os/exec"
	"strings"
	"sync"
	"syscall"
	"time"

	"tailscale.com/tnstate"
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

type clipRoute struct {
	local                       binding
	self, peer, remote, session string
}

func (s *service) resolve(target, source string) clipRoute {
	b := current()
	if b.ip == "" {
		return clipRoute{}
	}
	addr, _ := netip.ParseAddr(source)
	st, p, session := s.lb.TailNovaTransferPeer(target, addr)
	self := tnstate.Identity(st)
	if self == "" || tnstate.TextAddress(st.Self).String() != b.ip || !tnstate.Capabilities(st, p).Text {
		return clipRoute{}
	}
	ip := tnstate.TextAddress(p)
	remote := ip.String()
	if source != "" && (addr != ip || source != remote) {
		return clipRoute{}
	}
	return clipRoute{b, self, tnstate.PeerKey(p.UserID, p.ID), remote, session}
}

func (s *service) receive(l net.Listener, b binding) {
	slots := make(chan struct{}, 4)
	var mu sync.Mutex
	sources := map[string]bool{}
	for {
		c, e := l.Accept()
		if e != nil {
			return
		}
		addr, ok := c.RemoteAddr().(*net.TCPAddr)
		if !ok || !tail.Contains(addr.AddrPort().Addr().Unmap()) {
			c.Close()
			continue
		}
		source := addr.IP.String()
		mu.Lock()
		if sources[source] {
			mu.Unlock()
			c.Close()
			continue
		}
		select {
		case slots <- struct{}{}:
			sources[source] = true
			mu.Unlock()
			go func() {
				defer func() { c.Close(); mu.Lock(); delete(sources, source); mu.Unlock(); <-slots }()
				s.incoming(c, b)
			}()
		default:
			mu.Unlock()
			c.Close()
		}
	}
}

func (s *service) incoming(c net.Conn, b binding) {
	until := time.Now().Add(12 * time.Second)
	c.SetDeadline(time.Now().Add(2 * time.Second))
	source := c.RemoteAddr().(*net.TCPAddr).IP.String()
	rt := s.resolve("", source)
	if rt.local != b || rt.self == "" {
		return
	}
	r := bufio.NewReader(c)
	h := header(r)
	if !strings.HasPrefix(h, "PUT /clipboard/") {
		return
	}
	c.SetDeadline(until)
	receiveText(c, r, h, rt.self, b.ip, func(text []byte) bool {
		timer := time.NewTimer(time.Until(until))
		defer timer.Stop()
		select {
		case s.clipCommit <- struct{}{}:
			defer func() { <-s.clipCommit }()
		case <-timer.C:
			return false
		}
		return rt == s.resolve("", source) && s.write(rt, text, until)
	})
}

// The private stdin/stdout pair is inherited only by the Binder helper.
// It requests fresh authorization before writing and again for a locked refresh.
func (s *service) write(rt clipRoute, text []byte, until time.Time) bool {
	// The clipCommit lane serializes admission. Retire the previous refresh
	// completely before any newer Binder write can start.
	s.refresh.Lock()
	oldCancel, oldDone := s.refresh.cancel, s.refresh.done
	s.refresh.Unlock()
	if oldCancel != nil {
		oldCancel()
	}
	if oldDone != nil {
		timer := time.NewTimer(time.Until(until))
		defer timer.Stop()
		select {
		case <-oldDone:
		case <-timer.C:
			return false
		}
	}
	ctx, cancel, err := s.lb.TailNovaRequestContext(context.Background(), rt.self, rt.session, true)
	if err != nil {
		return false
	}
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
	if e != nil || msg[0] != 'Y' || !kill.Stop() || ctx.Err() != nil || rt != s.resolve("", rt.remote) {
		return false
	}
	handed = true
	s.refresh.Lock()
	done := make(chan struct{})
	s.refresh.cancel, s.refresh.done = cancel, done
	s.refresh.Unlock()
	go func() {
		defer close(done)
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
	if rt.self != j.account || rt.peer != j.peerKey || rt.session != j.session || binder(ctx, "owner").Run() != nil {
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
