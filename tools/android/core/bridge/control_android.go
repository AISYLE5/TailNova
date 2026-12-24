// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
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
	"tailscale.com/version"
)

const home = "/data/adb/tailscale"
const socket = home + "/run/core.sock"

type service struct {
	accountLock sync.Mutex
	delivery    struct {
		sync.Mutex
		active, again, pull bool
	}
	lb           *ipnlocal.LocalBackend
	client       local.Client
	jobs         queue
	health       healthCache
	policyRepair chan struct{}
	refresh      struct {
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
	s := &service{lb: lb, policyRepair: make(chan struct{}, 1), client: local.Client{Socket: home + "/tailscaled.sock", UseSocketOnly: true}}
	go s.serve(listener)
	changed <- struct{}{}
	lb.NetMon().RegisterChangeCallback(func(*netmon.ChangeDelta) {
		s.health.invalidate()
		select {
		case changed <- struct{}{}:
		default:
		}
	})
	go func() {
		var bound binding
		var l net.Listener
		var retry <-chan time.Time
		var policy policyCache
		ended := make(chan net.Listener, 1)
		for {
			networkChanged := false
			select {
			case <-changed:
				networkChanged = true
			case <-s.policyRepair:
				syncPolicy(&policy, true)
				continue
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
				networkChanged = true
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
			if networkChanged {
				syncPolicy(&policy, false)
			}
		}
	}()
}

func syncPolicy(cache *policyCache, force bool) {
	st, err := os.Stat(home + "/bypass.conf")
	// A configuration that was removed or emptied must still clear a plan
	// previously installed by this process.
	if (err != nil || st.Size() == 0) && len(cache.want) == 0 {
		return
	}
	if force {
		cache.valid = false
	}
	_, _ = runCached(home, "/data/misc/net/rt_tables", []string{"sync"}, cache)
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
	case "TN4 admin\n":
		raw, err := io.ReadAll(io.LimitReader(r, 16385))
		if err != nil || len(raw) == 0 || len(raw) > 16384 || raw[len(raw)-1] != 0 {
			return
		}
		c.SetDeadline(time.Now().Add(25 * time.Second))
		s.admin(c, strings.Split(string(raw[:len(raw)-1]), "\x00"))
	case "TN4 drain\n", "TN4 pull\n", "TN4 arrival\n":
		s.deliver(op == "TN4 pull\n")
	case "TN4 health\n":
		fmt.Fprintln(c, s.probe())
		// Recover external firewall/rule edits on the existing guard cadence,
		// without making the guard wait for iptables.
		select {
		case s.policyRepair <- struct{}{}:
		default:
		}
	case "TN4 watch\n":
		line, err := r.ReadSlice('\n')
		if err != nil {
			return
		}
		meta := strings.Split(string(line[:len(line)-1]), "\t")
		if len(meta) != 4 {
			return
		}
		c.SetDeadline(time.Time{})
		ctx, cancel := context.WithCancel(context.Background())
		defer cancel()
		go func() { r.ReadByte(); cancel() }()
		events := make(chan struct{}, 1)
		// Kernel changes and the independent guard sample can change health
		// even if no IPN state/peer notification is emitted.
		go func() {
			for {
				select {
				case <-ctx.Done():
					return
				case <-s.health.changed():
					select {
					case events <- struct{}{}:
					default:
					}
				}
			}
		}()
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
		output := distinctWriter{dst: c}
		streamChanges(ctx, events, 300*time.Millisecond, func() bool {
			c.SetWriteDeadline(time.Now().Add(5 * time.Second))
			return s.dashboard(&output, meta, false)
		})
	case "TN4 status\n":
		var id [32]byte
		if _, err := io.ReadFull(r, id[:]); err != nil {
			return
		}
		if _, err := r.ReadByte(); err != io.EOF {
			return
		}
		c.SetDeadline(time.Now().Add(110 * time.Second))
		fmt.Fprintln(c, s.jobs.status(string(id[:])))
	case "TN4 enqueue\n":
		data := readFrame(r)
		ack := s.jobs.enqueue(data, s.send)
		fmt.Fprintln(c, ack)
		if ack == "queued" {
			c.SetDeadline(time.Now().Add(110 * time.Second))
			fmt.Fprintln(c, s.jobs.status(string(data[2:34])))
		}
	case "TN4 file\n":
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
const abi = "TailNova-ABI-4"

func Command() {
	if len(os.Args) < 2 {
		return
	}
	switch os.Args[1] {
	case "--tailnova-info":
		fmt.Println(abi, version.Short())
	case "--tailnova-admin":
		if os.Getuid() != 0 || len(os.Args) < 5 {
			os.Exit(1)
		}
		(*service)(nil).admin(os.Stdout, os.Args[2:])
	case "--tailnova-clear":
		if os.Getuid() != 0 {
			os.Exit(1)
		}
		if _, e := run(home, "/data/misc/net/rt_tables", []string{"clear"}); e != nil {
			os.Exit(1)
		}
	default:
		return
	}
	os.Exit(0)
}
