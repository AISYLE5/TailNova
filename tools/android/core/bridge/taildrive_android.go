// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"crypto/rand"
	"errors"
	"net"
	"net/http"
	"os"
	"path"
	"strconv"
	"strings"
	"sync"
	"time"

	"tailscale.com/ipn"
)

type driveJob struct {
	sync.Mutex
	id, state, detail string
	cancel            context.CancelFunc
}

var driveHTTP = &http.Client{Transport: &http.Transport{Proxy: nil, DisableCompression: true, DisableKeepAlives: true, ResponseHeaderTimeout: 12 * time.Second, DialContext: (&net.Dialer{Timeout: 6 * time.Second, Control: bind}).DialContext}, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}

func (s *service) taildrive(args []string) (document, error) {
	bad := errors.New("drive-path")
	if len(args) == 0 {
		return nil, bad
	}
	j := &s.driveJob
	if args[0] == "status" || args[0] == "cancel" {
		j.Lock()
		defer j.Unlock()
		if len(args) != 2 || args[1] == "" || args[1] != j.id {
			return nil, errors.New("drive-job-gone")
		}
		if args[0] == "cancel" && j.cancel != nil {
			j.cancel()
		}
		return document{"ok": true, "state": j.state, "detail": j.detail}, nil
	}
	if s.lb == nil || s.lb.State() != ipn.Running {
		return nil, errors.New("drive-offline")
	}
	if !s.lb.DriveAccessEnabled() {
		st := s.lb.Status()
		if st == nil || st.Self == nil || st.Self.CapMap == nil {
			return nil, errors.New("drive-state-unknown")
		}
		return nil, errors.New("drive-setup-needed")
	}
	if len(args) < 2 || !goodDrivePath(args[1]) {
		return nil, bad
	}
	p := args[1]
	profile := s.lb.CurrentProfile()
	if !profile.Valid() || profile.ID() == "" {
		return nil, errors.New("drive-offline")
	}
	scope := string(profile.ID())
	if args[0] == "list" && len(args) == 4 {
		if args[3] != scope && !(p == "/" && args[2] == "0" && args[3] == "-") {
			return nil, errors.New("drive-account")
		}
		offset, e := strconv.Atoi(args[2])
		if e != nil || offset < 0 {
			return nil, bad
		}
		ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
		defer cancel()
		items, e := driveList(ctx, driveHTTP, p)
		if e != nil {
			return nil, e
		}
		if q := s.lb.CurrentProfile(); !q.Valid() || string(q.ID()) != scope {
			return nil, errors.New("drive-account")
		}
		offset = min(offset, len(items))
		end := offset
		// Keep replies well within the local admin frame and support large listings.
		for size := 0; end < len(items) && end-offset < 40 && size+len(items[end].Name) < 3600; end++ {
			size += len(items[end].Name)
		}
		return document{"ok": true, "scope": scope, "items": items[offset:end], "next": end, "more": end < len(items)}, nil
	}
	if args[0] != "get" || len(args) != 3 || strings.Count(p, "/") < 4 {
		return nil, bad
	}
	if args[2] != scope {
		return nil, errors.New("drive-account")
	}
	saved, e := read(home + "/taildrop.dir")
	if e != nil {
		return nil, e
	}
	j.Lock()
	defer j.Unlock()
	if j.state == "running" {
		return nil, errors.New("drive-busy")
	}
	id := rand.Text()
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Hour)
	j.id, j.state, j.detail, j.cancel = id, "running", "", cancel
	go func() {
		defer cancel()
		r, e := driveRequest(ctx, driveHTTP, "GET", p)
		if e == nil {
			if q := s.lb.CurrentProfile(); !q.Valid() || string(q.ID()) != scope {
				r.Body.Close()
				e = errors.New("drive-account")
			}
		}
		if e == nil {
			defer r.Body.Close()
			var root *os.Root
			root, e = os.OpenRoot("/storage")
			if e == nil {
				defer root.Close()
				var dir string
				dir, e = prepareReceiveDir(root, saved)
				if e == nil {
					e = exportFile(root, dir, path.Base(p), r.Body, r.ContentLength)
				}
				if e != nil && ctx.Err() == nil {
					e = errors.New("drive-save")
				}
			} else {
				e = errors.New("drive-save")
			}
		}
		j.Lock()
		defer j.Unlock()
		j.cancel = nil
		if e == nil {
			j.state = "done"
			j.detail = receivePath(saved)
		} else {
			j.state = "failed"
			j.detail = e.Error()
			if ctx.Err() != nil {
				j.detail = "drive-canceled"
			}
		}
	}()
	return document{"ok": true, "id": id}, nil
}
