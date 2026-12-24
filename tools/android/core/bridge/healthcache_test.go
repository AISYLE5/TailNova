// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bytes"
	"errors"
	"testing"
	"time"
)

func TestHealthCache(t *testing.T) {
	var h healthCache
	now := time.Now()
	k := healthKey{state: "Running", families: 1}
	calls := 0
	value := "ok"
	check := func() string { calls++; return value }
	event := h.changed()
	if h.measure(k, false, now, check) != "ok" || calls != 1 {
		t.Fatal("first probe")
	}
	select {
	case <-event:
	default:
		t.Fatal("first observation not notified")
	}
	event = h.changed()
	value = "route4"
	if h.measure(k, false, now.Add(time.Second), check) != "ok" || calls != 1 {
		t.Fatal("cached dashboard probe")
	}
	if h.measure(k, true, now.Add(time.Second), check) != "route4" || calls != 2 {
		t.Fatal("guard reused cache")
	}
	select {
	case <-event:
	default:
		t.Fatal("guard change not notified")
	}
	value = "ok"
	h.invalidate()
	if h.measure(k, false, now.Add(2*time.Second), check) != "ok" || calls != 3 {
		t.Fatal("network invalidation missed")
	}
	k.families = 3
	if h.measure(k, false, now.Add(3*time.Second), check) != "ok" || calls != 4 {
		t.Fatal("family change missed")
	}
	if h.measure(k, false, now.Add(19*time.Second), check) != "ok" || calls != 5 {
		t.Fatal("cache expiry missed")
	}
}

type interruptedWriter struct {
	fail bool
	buf  bytes.Buffer
}

func (w *interruptedWriter) Write(p []byte) (int, error) {
	if w.fail {
		return 0, errors.New("interrupted")
	}
	return w.buf.Write(p)
}
func TestDistinctWriter(t *testing.T) {
	var dst interruptedWriter
	w := distinctWriter{dst: &dst}
	for _, text := range []string{"a\n", "a\n", "b\n", "a\n"} {
		if _, err := w.Write([]byte(text)); err != nil {
			t.Fatal(err)
		}
	}
	if dst.buf.String() != "a\nb\na\n" {
		t.Fatal(dst.buf.String())
	}
	dst.fail = true
	if _, err := w.Write([]byte("c\n")); err == nil {
		t.Fatal("lost write error")
	}
	dst.fail = false
	w.Write([]byte("c\n"))
	if dst.buf.String() != "a\nb\na\nc\n" {
		t.Fatal("failed frame cached")
	}
}
