// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"bytes"
	"context"
	"encoding/binary"
	"io"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"
)

func nodeID(id string) bool {
	if len(id) == 0 || len(id) > 96 {
		return false
	}
	for _, ch := range id {
		if !(ch >= 'a' && ch <= 'z' || ch >= 'A' && ch <= 'Z' || ch >= '0' && ch <= '9' || ch == '_' || ch == '-') {
			return false
		}
	}
	return true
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
)

type job struct {
	id, target string
	text       []byte
	done       chan struct{}
	result     receipt
	finished   time.Time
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
	if n < 1 || n > 96 {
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
	for _, c := range data[2:34] {
		if !(c >= '0' && c <= '9' || c >= 'a' && c <= 'f') {
			return "invalid"
		}
	}
	n := int(binary.BigEndian.Uint16(data[34:]))
	if n < 1 || n > 96 || len(data) < 40+n || int(binary.BigEndian.Uint32(data[36+n:])) != len(data)-40-n || !valid(data[40+n:]) {
		return "invalid"
	}
	if !nodeID(string(data[36 : 36+n])) {
		return "invalid"
	}
	q.Lock()
	defer q.Unlock()
	if q.history == nil {
		q.history = make(map[string]*job)
	}
	if existing := q.history[string(data[2:34])]; existing != nil && (existing.finished.IsZero() || time.Since(existing.finished) < 10*time.Minute) {
		return "queued"
	}
	if len(q.pending) >= 8 {
		return "busy"
	}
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
	id := string(data[2:34])
	j := &job{id: id, target: string(data[36 : 36+n]), text: data[40+n:], done: make(chan struct{})}
	q.history[id] = j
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
		j.text = nil
		j.result = result
		j.finished = time.Now()
		close(j.done)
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

func sendText(c io.ReadWriter, id, ip string, text []byte, authorized func() bool) receipt {
	r := bufio.NewReader(c)
	if _, e := io.WriteString(c, clipPrefix(id, ip)+strconv.Itoa(len(text))+"\r\n\r\n"); e != nil || header(r) != ready || !authorized() {
		return failedReceipt
	}
	if _, e := c.Write(text); e != nil {
		return failedReceipt
	}
	switch header(r) {
	case written:
		return writtenReceipt
	case accepted:
		return acceptedReceipt
	default:
		return failedReceipt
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
