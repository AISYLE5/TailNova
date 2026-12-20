// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"time"
	"unicode/utf8"

	"tailscale.com/client/local"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnlocal"
	"tailscale.com/net/netmon"
	"tailscale.com/tailcfg"
)

const home = "/data/adb/tailscale"
const socket = home + "/run/core.sock"

type service struct {
	lb      *ipnlocal.LocalBackend
	changed chan struct{}
	jobs    queue
	refresh struct {
		sync.Mutex
		cancel context.CancelFunc
	}
}

func Start(lb *ipnlocal.LocalBackend) {
	if os.Getuid() != 0 || os.Getenv("HOME") != home+"/" {
		return
	}
	// Never replace a live daemon's endpoint.
	if c, e := net.DialTimeout("unix", socket, time.Second); e == nil {
		c.Close()
		return
	}
	path := fmt.Sprintf("%s.%d", socket, os.Getpid())
	listener, e := net.ListenUnix("unix", &net.UnixAddr{Name: path, Net: "unix"})
	if e != nil {
		return
	}
	if os.Chmod(path, 0600) != nil || os.Rename(path, socket) != nil {
		listener.Close()
		return
	}
	changed := make(chan struct{}, 1)
	s := &service{lb: lb, changed: changed}
	go s.serve(listener)
	lb.NetMon().RegisterChangeCallback(func(*netmon.ChangeDelta) {
		select {
		case changed <- struct{}{}:
		default:
		}
	})
	select {
	case changed <- struct{}{}:
	default:
	}
	go func() {
		var bound binding
		var l net.Listener
		ended := make(chan net.Listener, 1)
		for {
			select {
			case <-changed:
			case previous := <-ended:
				if previous != l {
					continue
				}
				l.Close()
				l = nil
			}
			time.Sleep(200 * time.Millisecond)
			next := current()
			if next != bound || l == nil {
				if l != nil {
					l.Close()
					l = nil
				}
				bound = next
				if next.ip != "" {
					l = listen(next)
					if l != nil {
						go func(listener net.Listener, address binding) { s.receive(listener, address); ended <- listener }(l, next)
					}
				}
			}
			syncPolicy()
		}
	}()
}

func syncPolicy() {
	if st, e := os.Stat(home + "/bypass.conf"); e == nil && st.Size() > 0 {
		run(home, "/data/misc/net/rt_tables", []string{"sync"})
	}
}

func trusted(c *net.UnixConn) bool {
	raw, e := c.SyscallConn()
	if e != nil {
		return false
	}
	ok := false
	e = raw.Control(func(fd uintptr) {
		u, err := syscall.GetsockoptUcred(int(fd), syscall.SOL_SOCKET, syscall.SO_PEERCRED)
		ok = err == nil && u.Uid == 0
	})
	return e == nil && ok
}
func (s *service) serve(l *net.UnixListener) {
	defer l.Close()
	slots := make(chan struct{}, 16)
	for {
		c, e := l.AcceptUnix()
		if e != nil {
			return
		}
		if !trusted(c) {
			c.Close()
			continue
		}
		select {
		case slots <- struct{}{}:
			go func() { defer func() { c.Close(); <-slots }(); s.handle(c) }()
		default:
			c.Close()
		}
	}
}

func (s *service) handle(c net.Conn) {
	c.SetDeadline(time.Now().Add(10 * time.Second))
	r := bufio.NewReaderSize(c, 1024)
	line, e := r.ReadSlice('\n')
	if e != nil {
		return
	}
	op := string(line)
	switch op {
	case "TB1 policy\n":
		raw, err := io.ReadAll(io.LimitReader(r, 8210))
		if err != nil || len(raw) == 0 || len(raw) >= 8210 || raw[len(raw)-1] != 0 {
			return
		}
		args := strings.Split(string(raw[:len(raw)-1]), "\x00")
		if !(len(args) == 1 && args[0] == "show" || len(args) == 3 && args[0] == "set") {
			return
		}
		result, err := run(home, "/data/misc/net/rt_tables", args)
		result.OK = err == nil
		if err != nil {
			result.Config = ""
			result.Error = err.Error()
		}
		json.NewEncoder(c).Encode(result)
	case "TB1 online\n":
		fmt.Fprintln(c, "TB1")
	case "TB1 network\n":
		select {
		case s.changed <- struct{}{}:
		default:
		}
		fmt.Fprintln(c, "TB1")
	case "TB1 sync\n":
		syncPolicy()
		fmt.Fprintln(c, "ok")
	case "TB1 health\n":
		fmt.Fprintln(c, s.probe())
	case "TB1 snapshot\n":
		meta, err := r.ReadSlice('\n')
		if err == nil {
			s.dashboard(c, strings.Split(string(meta[:len(meta)-1]), "\t"))
		}
	case "TB1 watch\n":
		c.SetDeadline(time.Time{})
		ctx, cancel := context.WithCancel(context.Background())
		defer cancel()
		go func() { r.ReadByte(); cancel() }()
		s.lb.WatchNotifications(ctx, ipn.NotifyInitialState|ipn.NotifyPeerChanges|ipn.NotifyNoPrivateKeys, nil, func(n *ipn.Notify) bool {
			if n.ErrMessage != nil {
				return false
			}
			if n.State != nil || n.SelfChange != nil || n.Prefs != nil || n.Health != nil || len(n.PeersChanged)+len(n.PeersRemoved) > 0 {
				c.SetWriteDeadline(time.Now().Add(time.Second))
				_, err := io.WriteString(c, "TB1\n")
				return err == nil
			}
			return true
		})
	case "TB1 enqueue\n", "TB1 status\n":
		data, err := io.ReadAll(io.LimitReader(r, 360001))
		if err != nil || len(data) > 360000 {
			return
		}
		if len(data) == 32 && op == "TB1 status\n" {
			fmt.Fprintln(c, s.jobs.status(string(data)))
		} else if op == "TB1 enqueue\n" {
			fmt.Fprintln(c, s.jobs.enqueue(data, s.send))
		}
	case "TB1 file\n":
		var id, name64 string
		var size int64
		header, err := r.ReadSlice('\n')
		if err != nil {
			return
		}
		if n, e := fmt.Sscan(string(header), &id, &size, &name64); n != 3 || e != nil || !nodeID(id) || size < 1 || size > 1<<50 {
			return
		}
		data, err := base64.StdEncoding.DecodeString(name64)
		name := string(data)
		if err != nil || len(data) > 255 || !utf8.Valid(data) || name == "" || name == "." || name == ".." || filepath.Base(name) != name || strings.ContainsAny(name, "\x00\r\n\\") {
			return
		}
		st := s.lb.Status()
		if st.BackendState != "Running" {
			return
		}
		for _, p := range st.Peer {
			if string(p.ID) != id || !p.Online {
				continue
			}
			budget := int64(300)
			if size > 40000000 {
				budget = min(14400, 300+size/100000)
			}
			until := time.Now().Add(time.Duration(budget) * time.Second)
			c.SetDeadline(until)
			ctx, cancel := context.WithDeadline(context.Background(), until)
			defer cancel()
			if _, err = io.WriteString(c, "ready\n"); err != nil {
				return
			}
			lc := local.Client{Socket: home + "/tailscaled.sock", UseSocketOnly: true}
			if lc.PushFile(ctx, tailcfg.StableNodeID(id), size, name, io.LimitReader(r, size)) == nil {
				io.WriteString(c, "ok\n")
			}
			return
		}
	}
}
