// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
	"fmt"
	"io"
	"net"
	"net/netip"
	"os"
	"strings"
	"sync"
	"syscall"
	"time"

	"tailnova.local/daemon/route"
	"tailscale.com/client/local"
	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnlocal"
	"tailscale.com/net/netmon"
	"tailscale.com/version"
)

const home = "/data/adb/tailscale"
const socket = home + "/run/core.sock"

type service struct {
	accountLock sync.Mutex
	clipCommit  chan struct{}
	delivery    struct {
		sync.Mutex
		active, again bool
		warned        bool
		retryTimer    *time.Timer
		retryCount    int
		scope         inboxScope
		cancel        context.CancelFunc
	}
	lb          *ipnlocal.LocalBackend
	client      local.Client
	jobs        queue
	files       fileTransfers
	policySync  chan struct{}
	policyWork  sync.Mutex
	policyState bypassState
	policyCache policyCache
	refresh     struct {
		sync.Mutex
		cancel context.CancelFunc
		done   chan struct{}
	}
}

// Wake an already-coalesced event lane without blocking its producer.
func pulse(ch chan<- struct{}) {
	select {
	case ch <- struct{}{}:
	default:
	}
}

func statusChanged(n *ipn.Notify) bool {
	return n.State != nil || n.Prefs != nil || n.SelfChange != nil || n.Health != nil || n.TailNovaSessionChanged || n.TailNovaStatusChanged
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
	topologyChanged := make(chan struct{}, 1)
	deliveryChanged := make(chan struct{}, 1)
	s := &service{lb: lb, clipCommit: make(chan struct{}, 1), policySync: make(chan struct{}, 1), client: local.Client{Socket: home + "/tailscaled.sock", UseSocketOnly: true}}
	go s.serve(listener)
	go func() {
		for range deliveryChanged {
			s.deliver(true)
		}
	}()
	go lb.WatchNotifications(context.Background(), ipn.NotifyInitialState|ipn.NotifyInitialPrefs|ipn.NotifyNoPrivateKeys, nil, func(n *ipn.Notify) bool {
		if n.State != nil || n.SelfChange != nil || n.TailNovaSessionChanged || n.TailNovaInboxChanged {
			pulse(deliveryChanged)
		}
		if statusChanged(n) {
			pulse(changed)
		}
		return true
	})

	topologyChanged <- struct{}{}
	lb.NetMon().RegisterTailNovaRouteCallback(func(prefixes []netip.Prefix) {
		if !s.bypassRouteRelevant(prefixes) {
			return
		}
		pulse(topologyChanged)
	})
	lb.NetMon().RegisterChangeCallback(func(*netmon.ChangeDelta) { pulse(topologyChanged) })
	go func() {
		var bound binding
		var l net.Listener
		var retry <-chan time.Time
		ended := make(chan net.Listener, 1)
		for {
			networkChanged, topology := false, false
			select {
			case <-changed:
				networkChanged = true
			case <-topologyChanged:
				networkChanged, topology = true, true
			case <-s.policySync:
				s.syncPolicy(true, true)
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
			select {
			case <-topologyChanged:
				networkChanged, topology = true, true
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
				s.syncPolicy(false, topology)
			}
		}
	}()
}

func (s *service) policyEnvironment() policyEnvironment {
	if s == nil {
		return policyEnvironment{}
	}
	profile, session, running, exit, managed, protected := s.lb.TailNovaBypassEnvironment()
	return policyEnvironment{Running: running, Exit: exit, Managed: managed, Protected: protected, Profile: profile, Session: session, Live: true}
}
func (s *service) syncPolicy(force, topology bool) {
	s.policyWork.Lock()
	defer s.policyWork.Unlock()
	cache := &s.policyCache
	env := s.policyEnvironment()
	if !force && cache.sameEnvironment(env) && (!topology || !s.policyState.enabled() && len(cache.want) == 0) {
		return
	}
	if force {
		cache.valid = false
	}
	env.Current = s.policyEnvironment
	res, err := runWithEnvironment(home, "/data/misc/net/rt_tables", []string{"sync"}, cache, env)
	s.publishBypass(res, err)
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
	case "TN1 admin\n":
		const adminLimit = 18 << 10 // guard frame plus supervisor metadata
		raw, err := io.ReadAll(io.LimitReader(r, adminLimit+1))
		if err != nil || len(raw) == 0 || len(raw) > adminLimit || raw[len(raw)-1] != 0 {
			return
		}
		c.SetDeadline(time.Now().Add(25 * time.Second))
		s.admin(c, strings.Split(string(raw[:len(raw)-1]), "\x00"))
	case "TN1 pull\n":
		s.deliver(true)
	case "TN1 policy-sync\n":
		// Reconcile managed rules independently of status or network testing.
		pulse(s.policySync)
	case "TN1 watch\n":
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
		go func() {
			defer cancel()
			s.lb.WatchNotifications(ctx, ipn.NotifyInitialState|ipn.NotifyNoPrivateKeys, nil, func(n *ipn.Notify) bool {
				if n.ErrMessage != nil {
					return false
				}
				if statusChanged(n) {
					pulse(events)
				}
				return true
			})
		}()
		bypassChanged := s.bypassChanged()
		go func() {
			for {
				select {
				case <-ctx.Done():
					return
				case <-bypassChanged:
					bypassChanged = s.bypassChanged()
					pulse(events)
				}
			}
		}()
		output := distinctWriter{dst: c}
		streamChanges(ctx, events, 300*time.Millisecond, func() bool {
			c.SetWriteDeadline(time.Now().Add(5 * time.Second))
			return s.dashboard(&output, meta)
		})
	case "TN1 status\n":
		var id [32]byte
		if _, err := io.ReadFull(r, id[:]); err != nil {
			return
		}
		if _, err := r.ReadByte(); err != io.EOF {
			return
		}
		c.SetDeadline(time.Now().Add(110 * time.Second))
		fmt.Fprintln(c, s.jobs.status(string(id[:])))
	case "TN1 enqueue\n":
		data := readFrame(r)
		ack := s.jobs.enqueue(data, s.send)
		fmt.Fprintln(c, ack)
		if ack == "queued" {
			c.SetDeadline(time.Now().Add(110 * time.Second))
			fmt.Fprintln(c, s.jobs.status(string(data[2:34])))
		}
	case "TN1 file\n":
		s.file(c, r)
	case "TN1 cancel\n":
		line, err := r.ReadSlice('\n')
		if err != nil {
			return
		}
		fields := strings.Fields(string(line))
		if len(fields) != 2 || !transferID(fields[1]) {
			return
		}
		if _, err := r.ReadByte(); err != io.EOF {
			return
		}
		switch fields[0] {
		case "file":
			s.files.stop(fields[1])
			fmt.Fprintln(c, "cancelling")
		case "clip":
			c.SetDeadline(time.Now().Add(115 * time.Second))
			fmt.Fprintln(c, s.jobs.cancel(fields[1]))
		}
	}
}

// Called by the monolithic binary before flag parsing, including when stopped.
const abi = "TailNova-ABI-1"

func Command() {
	if len(os.Args) < 2 {
		return
	}
	switch os.Args[1] {
	case "--tailnova-info":
		fmt.Println(abi, version.Short(), coreRevision)
	case "--tailnova-admin":
		if os.Getuid() != 0 || len(os.Args) < 5 {
			os.Exit(1)
		}
		(*service)(nil).admin(os.Stdout, os.Args[2:])
	case "--tailnova-clear":
		if os.Getuid() != 0 {
			os.Exit(1)
		}
		_, bypassErr := runWithEnvironment(home, "/data/misc/net/rt_tables", []string{"clear"}, nil, policyEnvironment{})
		baseErr := route.ReconcileCore(false, false, 0, 0, 0, 0)
		if bypassErr != nil || baseErr != nil {
			os.Exit(1)
		}
	default:
		return
	}
	os.Exit(0)
}
