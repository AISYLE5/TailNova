// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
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
	accountLock sync.Mutex
	lb          *ipnlocal.LocalBackend
	client      local.Client
	jobs        queue
	refresh     struct {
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
	s := &service{lb: lb, client: local.Client{Socket: home + "/tailscaled.sock", UseSocketOnly: true}}
	go s.serve(listener)
	changed <- struct{}{}
	lb.NetMon().RegisterChangeCallback(func(*netmon.ChangeDelta) {
		select {
		case changed <- struct{}{}:
		default:
		}
	})
	go func() {
		var bound binding
		var l net.Listener
		var retry <-chan time.Time
		ended := make(chan net.Listener, 1)
		for {
			select {
			case <-changed:
			case <-retry:
			case previous := <-ended:
				if previous != l {
					continue
				}
				l.Close()
				l = nil
			}
			retry = nil
			time.Sleep(200 * time.Millisecond)
			// Any network events already queued are covered by current().
			select {
			case <-changed:
			default:
			}
			next := current()
			if next != bound || l == nil {
				if l != nil {
					l.Close()
					l = nil
				}
				bound = next
				if next.ip != "" {
					l = listen(next)
					if l == nil {
						retry = time.After(30 * time.Second)
					} else {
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
	case "TN3 account\n":
		cmd, err := r.ReadSlice('\n')
		if err != nil || len(cmd) > 64 {
			return
		}
		ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
		defer cancel()
		c.SetDeadline(time.Now().Add(22 * time.Second))
		s.account(ctx, c, string(cmd[:len(cmd)-1]))
	case "TN3 policy\n":
		policy(r, c)
	case "TN3 health\n":
		fmt.Fprintln(c, s.probe())
	case "TN3 snapshot\n", "TN3 watch\n":
		line, err := r.ReadSlice('\n')
		if err != nil {
			return
		}
		meta := strings.Split(string(line[:len(line)-1]), "\t")
		if len(meta) != 4 {
			return
		}
		if op == "TN3 snapshot\n" {
			s.dashboard(c, meta)
			return
		}
		c.SetDeadline(time.Time{})
		ctx, cancel := context.WithCancel(context.Background())
		defer cancel()
		go func() { r.ReadByte(); cancel() }()
		events := make(chan struct{}, 1)
		go func() {
			defer cancel()
			s.lb.WatchNotifications(ctx, ipn.NotifyInitialState|ipn.NotifyPeerPatches|ipn.NotifyPeerWireGuardState|ipn.NotifyNoPrivateKeys, nil, func(n *ipn.Notify) bool {
				if n.ErrMessage != nil {
					return false
				}
				if n.State != nil || n.SelfChange != nil || n.Prefs != nil || n.Health != nil ||
					len(n.PeersChanged)+len(n.PeersRemoved)+len(n.PeerChangedPatch)+len(n.PeerState) > 0 {
					select {
					case events <- struct{}{}:
					default:
					}
				}
				return true
			})
		}()
		streamChanges(ctx, events, 300*time.Millisecond, func() bool {
			c.SetWriteDeadline(time.Now().Add(5 * time.Second))
			return s.dashboard(c, meta)
		})
	case "TN3 status\n":
		var id [32]byte
		if _, err := io.ReadFull(r, id[:]); err != nil {
			return
		}
		if _, err := r.ReadByte(); err != io.EOF {
			return
		}
		c.SetDeadline(time.Now().Add(110 * time.Second))
		fmt.Fprintln(c, s.jobs.status(string(id[:])))
	case "TN3 enqueue\n":
		data := readFrame(r)
		ack := s.jobs.enqueue(data, s.send)
		fmt.Fprintln(c, ack)
		if ack == "queued" {
			c.SetDeadline(time.Now().Add(110 * time.Second))
			fmt.Fprintln(c, s.jobs.status(string(data[2:34])))
		}
	case "TN3 file\n":
		header, err := r.ReadSlice('\n')
		if err != nil {
			return
		}
		fields := strings.SplitN(string(header[:len(header)-1]), " ", 3)
		if len(fields) != 3 || !nodeID(fields[0]) {
			return
		}
		id, name := fields[0], fields[2]
		size, err := strconv.ParseInt(fields[1], 10, 64)

		if err != nil || size < 0 || size > 1<<50 || len(name) > 255 || !utf8.ValidString(name) || name == "" || name == "." || name == ".." || filepath.Base(name) != name || strings.ContainsAny(name, "\x00\r\n\\") {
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
			var body io.Reader = http.NoBody
			if size > 0 {
				body = io.LimitReader(r, size)
			}
			if s.client.PushFile(ctx, tailcfg.StableNodeID(id), size, name, body) == nil {
				io.WriteString(c, "ok\n")
			}
			return
		}
	}
}

// Called by the monolithic binary before flag parsing, including when stopped.
func Command() {
	if len(os.Args) != 2 {
		return
	}
	switch os.Args[1] {
	case "--tailnova-abi":
		fmt.Println("TailNova-ABI-3")
	case "--tailnova-policy":
		if os.Getuid() != 0 || !policy(os.Stdin, os.Stdout) {
			os.Exit(1)
		}
	case "--tailnova-clear":
		if os.Getuid() != 0 {
			os.Exit(1)
		}
		if _, err := run(home, "/data/misc/net/rt_tables", []string{"clear"}); err != nil {
			os.Exit(1)
		}
	default:
		return
	}
	os.Exit(0)
}

func policy(r io.Reader, w io.Writer) bool {
	raw, err := io.ReadAll(io.LimitReader(r, 8210))
	if err != nil || len(raw) == 0 || len(raw) >= 8210 || raw[len(raw)-1] != 0 {
		return false
	}
	args := strings.Split(string(raw[:len(raw)-1]), "\x00")
	if !(len(args) == 1 && args[0] == "show" || len(args) == 3 && args[0] == "set") {
		return false
	}
	result, err := run(home, "/data/misc/net/rt_tables", args)
	result.OK = err == nil
	if err != nil {
		result.Config = ""
		result.Error = err.Error()
	}
	return json.NewEncoder(w).Encode(result) == nil
}
