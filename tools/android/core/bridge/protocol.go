// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/binary"
	"io"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"
)

const maxBoundTarget = 268

func boundTarget(raw string) (session, account, peer, id string, ok bool) {
	if len(raw) > maxBoundTarget {
		return "", "", "", "", false
	}
	var rest string
	session, rest, ok = strings.Cut(raw, "|")
	if !ok || !transferID(session) {
		return "", "", "", "", false
	}
	account, peer, ok = strings.Cut(rest, "|")
	if !ok || !validExpectedAccount(account) || !validExpectedAccount(peer) || account == peer {
		return "", "", "", "", false
	}
	_, id, _ = strings.Cut(peer, ":")
	return session, account, peer, id, true
}

// Clipboard peers supported by TailNova on all three platforms.
func clipboardPeer(osName string) bool {
	switch strings.ToLower(osName) {
	case "windows", "linux", "android":
		return true
	default:
		return false
	}
}

const port = "43821"
const limit = 256 * 1024
const ready = "HTTP/1.1 100 Continue\r\n\r\n"
const accepted = "HTTP/1.1 202 Accepted\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
const written = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n"

func clipPrefix(id, ip string) string {
	return "PUT /clipboard/" + id + " HTTP/1.1\r\nHost: " + ip + ":" + port + "\r\nContent-Type: text/plain; charset=utf-8\r\nExpect: 100-continue\r\nConnection: close\r\nContent-Length: "
}
func header(r *bufio.Reader) string {
	var data [516]byte
	for i := range data {
		b, e := r.ReadByte()
		if e != nil {
			return ""
		}
		data[i] = b
		if i >= 3 && b == '\n' && string(data[i-3:i+1]) == "\r\n\r\n" && r.Buffered() == 0 {
			return string(data[:i+1])
		}
	}
	return ""
}
func valid(text []byte) bool {
	return len(text) > 0 && len(text) <= limit && utf8.Valid(text) && bytes.IndexByte(text, 0) < 0
}

type receipt uint8

const (
	failedReceipt receipt = iota
	writtenReceipt
	acceptedReceipt
	cancelledReceipt
	unconfirmedReceipt
)

type job struct {
	id, target, account, peerKey, session string
	fingerprint                           [32]byte
	text                                  []byte
	done                                  chan struct{}
	result                                receipt
	finished                              time.Time
	ctx                                   context.Context
	cancel                                context.CancelFunc
}
type queue struct {
	sync.Mutex
	history map[string]*job
	pending []*job
}

func (q *queue) status(id string) string {
	q.Lock()
	j := q.history[id]
	q.Unlock()
	if j == nil {
		return "unknown"
	}
	select {
	case <-j.done:
	default:
		timer := time.NewTimer(105 * time.Second)
		defer timer.Stop()
		select {
		case <-j.done:
		case <-timer.C:
			return "unknown"
		}
	}
	if time.Since(j.finished) >= 10*time.Minute {
		return "unknown"
	}
	return "done " + strconv.Itoa(int(j.result))
}

// Peek only the bounded metadata. Allocate the payload exactly once, and
// require EOF so extra bytes cannot be interpreted as another job.
func readFrame(r *bufio.Reader) []byte {
	p, err := r.Peek(36)
	if err != nil || binary.BigEndian.Uint16(p) != 32 {
		return nil
	}
	n := int(binary.BigEndian.Uint16(p[34:]))
	if n < 1 || n > maxBoundTarget {
		return nil
	}
	p, err = r.Peek(40 + n)
	if err != nil {
		return nil
	}
	size := binary.BigEndian.Uint32(p[36+n:])
	if size == 0 || size > limit {
		return nil
	}
	frame := make([]byte, 40+n+int(size))
	if _, err = io.ReadFull(r, frame); err != nil {
		return nil
	}
	if _, err = r.ReadByte(); err != io.EOF {
		return nil
	}
	return frame
}

func (q *queue) enqueue(data []byte, send func(*job) receipt) string {
	if len(data) < 42 || binary.BigEndian.Uint16(data) != 32 {
		return "invalid"
	}
	if !transferID(string(data[2:34])) {
		return "invalid"
	}
	n := int(binary.BigEndian.Uint16(data[34:]))
	if n < 1 || n > maxBoundTarget || len(data) < 40+n || int(binary.BigEndian.Uint32(data[36+n:])) != len(data)-40-n || !valid(data[40+n:]) {
		return "invalid"
	}
	session, account, peer, id, ok := boundTarget(string(data[36 : 36+n]))
	if !ok {
		return "invalid"
	}
	q.Lock()
	defer q.Unlock()
	if q.history == nil {
		q.history = make(map[string]*job)
	}
	fingerprint := sha256.Sum256(data[34:])
	if existing := q.history[string(data[2:34])]; existing != nil && (existing.finished.IsZero() || time.Since(existing.finished) < 10*time.Minute) {
		// An early cancellation is a tombstone with no admitted body.
		if existing.fingerprint != ([32]byte{}) && existing.fingerprint != fingerprint {
			return "invalid"
		}
		return "queued"
	}
	if len(q.pending) >= 8 {
		return "busy"
	}
	q.trim()
	jobID := string(data[2:34])
	ctx, cancel := context.WithCancel(context.Background())
	j := &job{id: jobID, fingerprint: fingerprint, target: id, account: account, peerKey: peer, session: session, text: data[40+n:], done: make(chan struct{}), ctx: ctx, cancel: cancel}
	q.history[jobID] = j
	q.pending = append(q.pending, j)
	if len(q.pending) == 1 {
		go q.deliver(j, send)
	}
	return "queued"
}
func (q *queue) deliver(j *job, send func(*job) receipt) {
	for {
		result := send(j)
		q.Lock()
		q.finish(j, result)
		q.pending[0] = nil
		q.pending = q.pending[1:]
		if len(q.pending) == 0 {
			q.Unlock()
			return
		}
		j = q.pending[0]
		q.Unlock()
	}
}

// Called with the queue locked. Keep only bounded, recent outcomes/tombstones.
func (q *queue) trim() {
	var oldest *job
	for k, prev := range q.history {
		if prev.finished.IsZero() {
			continue
		}
		if time.Since(prev.finished) >= 10*time.Minute {
			delete(q.history, k)
			continue
		}
		if oldest == nil || oldest.finished.After(prev.finished) {
			oldest = prev
		}
	}
	if len(q.history) >= 64 && oldest != nil {
		delete(q.history, oldest.id)
	}
}

func (q *queue) finish(j *job, result receipt) {
	if j.cancel != nil {
		j.cancel()
	}
	j.text = nil
	j.result = result
	j.finished = time.Now()
	close(j.done)
}

func (q *queue) cancel(id string) string {
	if !transferID(id) {
		return "invalid"
	}
	q.Lock()
	if q.history == nil {
		q.history = make(map[string]*job)
	}
	j := q.history[id]
	if j == nil {
		// The cancel may arrive before the corresponding enqueue frame.
		q.trim()
		j = &job{id: id, done: make(chan struct{})}
		q.history[id] = j
		q.finish(j, cancelledReceipt)
	} else if j.finished.IsZero() {
		if j.cancel != nil {
			j.cancel()
		}
		// pending[0] belongs to the active sender; remove only waiting jobs.
		for i := 1; i < len(q.pending); i++ {
			if q.pending[i] == j {
				copy(q.pending[i:], q.pending[i+1:])
				q.pending[len(q.pending)-1] = nil
				q.pending = q.pending[:len(q.pending)-1]
				q.finish(j, cancelledReceipt)
				break
			}
		}
	}
	q.Unlock()
	return q.status(id)
}

func receiveText(c io.Writer, r *bufio.Reader, h, id, ip string, commit func([]byte) bool) {
	start := clipPrefix(id, ip)
	size, err := strconv.Atoi(strings.TrimSuffix(strings.TrimPrefix(h, start), "\r\n\r\n"))
	if err != nil || size <= 0 || size > limit || h != start+strconv.Itoa(size)+"\r\n\r\n" {
		return
	}
	if _, err = io.WriteString(c, ready); err != nil {
		return
	}
	text := make([]byte, size)
	if _, err = io.ReadFull(r, text); err != nil || r.Buffered() != 0 || !valid(text) {
		return
	}
	if commit(text) {
		io.WriteString(c, accepted)
	}
}

func sendText(ctx context.Context, c io.ReadWriter, id, ip string, text []byte, authorized func() bool) receipt {
	beforeBody := func() receipt {
		if ctx.Err() == context.Canceled {
			return cancelledReceipt
		}
		return failedReceipt
	}
	if ctx.Err() != nil {
		return beforeBody()
	}
	r := bufio.NewReader(c)
	if _, e := io.WriteString(c, clipPrefix(id, ip)+strconv.Itoa(len(text))+"\r\n\r\n"); e != nil ||
		header(r) != ready || !authorized() || ctx.Err() != nil {
		return beforeBody()
	}
	if n, e := c.Write(text); e != nil || n != len(text) {
		return unconfirmedReceipt
	}
	switch header(r) {
	case written:
		return writtenReceipt
	case accepted:
		return acceptedReceipt
	default:
		return unconfirmedReceipt
	}
}

// Use a fixed window so sustained traffic cannot postpone delivery indefinitely.
// Events arriving during a write remain queued for the next window.
func streamChanges(ctx context.Context, events <-chan struct{}, window time.Duration, send func() bool) {
	for {
		select {
		case <-ctx.Done():
			return
		case <-events:
		}
		select {
		case <-ctx.Done():
			return
		case <-time.After(window):
		}
		select {
		case <-events:
		default:
		}
		if ctx.Err() != nil || !send() {
			return
		}
	}
}

// json.Encoder writes each complete dashboard document in one Write call.
// Keep just the last successful frame per subscriber, so traffic-only or
// duplicate daemon notifications don't cross the root pipe.
type distinctWriter struct {
	dst  io.Writer
	last []byte
}

func (w *distinctWriter) Write(p []byte) (int, error) {
	if bytes.Equal(w.last, p) {
		return len(p), nil
	}
	n, err := w.dst.Write(p)
	if err == nil && n != len(p) {
		err = io.ErrShortWrite
	}
	if err == nil {
		w.last = append(w.last[:0], p...)
	}
	return n, err
}
