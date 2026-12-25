// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"context"
	"fmt"
	"io"
	"net"
	"net/http"
	"path/filepath"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"tailscale.com/ipn"
	"tailscale.com/tailcfg"
)

func (s *service) file(c net.Conn, r *bufio.Reader) {
	header, err := r.ReadSlice('\n')
	if err != nil {
		return
	}
	fields := strings.SplitN(string(header[:len(header)-1]), " ", 4)
	if len(fields) != 4 || !transferID(fields[0]) || !nodeID(fields[1]) {
		io.WriteString(c, "rejected\n")
		return
	}
	id, target, name := fields[0], fields[1], fields[3]
	size, err := strconv.ParseInt(fields[2], 10, 64)
	if err != nil || size < 0 || size > 1<<50 || len(name) > 255 || !utf8.ValidString(name) ||
		name == "" || name == "." || name == ".." || filepath.Base(name) != name || strings.ContainsAny(name, "\x00\r\n\\") {
		io.WriteString(c, "rejected\n")
		return
	}
	st := s.lb.Status()
	if st.BackendState != "Running" {
		io.WriteString(c, "rejected\n")
		return
	}
	online := false
	for _, p := range st.Peer {
		if string(p.ID) == target && p.Online {
			online = true
			break
		}
	}
	if !online {
		io.WriteString(c, "rejected\n")
		return
	}
	budget := int64(300)
	if size > 40000000 {
		budget = min(14400, 300+size/100000)
	}
	until := time.Now().Add(time.Duration(budget) * time.Second)
	c.SetDeadline(until)
	ctx, cancel := context.WithDeadline(context.Background(), until)
	defer cancel()
	if !s.files.begin(id, cancel) {
		io.WriteString(c, "cancelled\n")
		return
	}
	defer s.files.end(id)
	// Cancellation also interrupts a body read blocked in the local pipe.
	stopRead := context.AfterFunc(ctx, func() { c.SetReadDeadline(time.Now()) })
	defer stopRead()

	body, length, contentType, escaped, err := fileBody(id, target, name, size, r)
	if err != nil {
		return
	}
	req, err := http.NewRequestWithContext(ctx, "POST", "http://local-tailscaled.sock/localapi/v0/file-put/"+target, body)
	if err != nil {
		return
	}
	req.ContentLength = length
	req.Header.Set("Content-Type", contentType)

	if _, err = io.WriteString(c, "ready\n"); err != nil {
		return
	}

	// The subscription exists only during this upload. Its exact ID, peer and
	// escaped name come from the manifest; unrelated outgoing files cannot
	// contribute bytes. The actual LocalAPI response confirms completion.
	watchCtx, stopWatch := context.WithCancel(ctx)
	added, stopped := make(chan struct{}), make(chan struct{})
	go func() {
		defer close(stopped)
		var reported int64 = -1
		s.lb.WatchNotifications(watchCtx, ipn.NotifyInitialOutgoingFiles|ipn.NotifyNoPrivateKeys,
			func() { close(added) }, func(n *ipn.Notify) bool {
				if n.ErrMessage != nil {
					return false
				}
				for _, f := range n.OutgoingFiles {
					if f == nil || f.ID != id || f.PeerID != tailcfg.StableNodeID(target) || f.Name != escaped ||
						f.DeclaredSize != size || f.Sent < 0 {
						continue
					}
					sent := min(size, f.Sent)
					if sent <= reported {
						continue
					}
					reported = sent
					c.SetWriteDeadline(minTime(until, time.Now().Add(5*time.Second)))
					if _, e := fmt.Fprintf(c, "progress %d\n", sent); e != nil {
						cancel()
						return false
					}
				}
				return true
			})
	}()
	// Progress is optional: failure to install a watcher never blocks sending.
	select {
	case <-added:
	case <-stopped:
	case <-ctx.Done():
	case <-time.After(time.Second):
	}
	res, err := s.client.DoLocalRequest(req)
	ok := false
	if res != nil {
		defer res.Body.Close()
		if err == nil && res.StatusCode == http.StatusOK {
			_, err = io.Copy(io.Discard, res.Body)
			ok = err == nil
		}
	}
	stopWatch()
	<-stopped
	c.SetWriteDeadline(time.Now().Add(5 * time.Second))
	switch {
	case ok:
		io.WriteString(c, "ok\n")
	case ctx.Err() == context.Canceled:
		io.WriteString(c, "cancelled\n")
	default:
		io.WriteString(c, "unconfirmed\n")
	}
}

func minTime(a, b time.Time) time.Time {
	if a.Before(b) {
		return a
	}
	return b
}
