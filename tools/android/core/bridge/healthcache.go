// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bytes"
	"io"
	"sync"
	"time"
)

// The guard's health request always measures the real kernel state. A live
// dashboard can reuse that result (or one recent dashboard probe) only for
// the same families and network epoch. There is no idle timer.
type healthKey struct {
	state    string
	families uint8
}

type healthCache struct {
	sync.Mutex
	key    healthKey
	value  string
	at     time.Time
	signal chan struct{}
}

func (h *healthCache) notifyLocked() {
	if h.signal != nil {
		close(h.signal)
		h.signal = nil
	}
}

func (h *healthCache) invalidate() {
	h.Lock()
	defer h.Unlock()
	h.at = time.Time{}
	h.notifyLocked()
}

func (h *healthCache) changed() <-chan struct{} {
	h.Lock()
	defer h.Unlock()
	if h.signal == nil {
		h.signal = make(chan struct{})
	}
	return h.signal
}

func (h *healthCache) measure(key healthKey, force bool, now time.Time, probe func() string) string {
	h.Lock()
	defer h.Unlock()
	if !force && h.key == key && !h.at.IsZero() && now.Sub(h.at) >= 0 && now.Sub(h.at) < 15*time.Second {
		return h.value
	}
	value := probe()
	if h.key != key || h.value != value {
		h.notifyLocked()
	}
	h.key, h.value, h.at = key, value, now
	return value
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
