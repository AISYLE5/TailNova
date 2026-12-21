// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"bytes"
	"context"
	"encoding/binary"
	"fmt"
	"strings"
	"testing"
	"time"
)

func request(id int, peer, text string) []byte {
	var b bytes.Buffer
	for _, v := range []string{fmt.Sprintf("%032x", id), peer} {
		binary.Write(&b, binary.BigEndian, uint16(len(v)))
		b.WriteString(v)
	}
	binary.Write(&b, binary.BigEndian, uint32(len(text)))
	b.WriteString(text)
	return b.Bytes()
}
func TestQueue(t *testing.T) {
	var q queue
	gate := make(chan struct{})
	sent := make(chan string, 8)
	send := func(j *job) bool { <-gate; sent <- string(j.text); return j.target == "node" }
	for i := range 8 {
		if q.enqueue(request(i, "node", fmt.Sprint(i)), send) != "queued" {
			t.Fatal(i)
		}
	}
	if q.enqueue(request(8, "node", "busy"), send) != "busy" || q.enqueue(request(1, "node", "duplicate"), send) != "queued" {
		t.Fatal("capacity or deduplication")
	}
	close(gate)
	for i := range 8 {
		if q.status(fmt.Sprintf("%032x", i)) != "done 1" || <-sent != fmt.Sprint(i) {
			t.Fatal("FIFO", i)
		}
	}
	if q.status("missing") != "unknown" {
		t.Fatal("missing job")
	}
	q.Lock()
	for _, j := range q.history {
		if j.text != nil {
			t.Error("retained body")
		}
		j.finished = time.Now().Add(-11 * time.Minute)
	}
	q.Unlock()
	if q.status(fmt.Sprintf("%032x", 0)) != "unknown" {
		t.Fatal("expired")
	}
}
func TestReject(t *testing.T) {
	var q queue
	for _, input := range [][]byte{nil, []byte("%%%"), request(1, "", "x"), request(2, "a/b", "x"), request(3, "b", "\x00"), request(4, "c", "\xff"), request(5, "n", strings.Repeat("x", limit+1))} {
		if q.enqueue(input, func(*job) bool { return false }) != "invalid" {
			t.Fatal("bad request accepted")
		}
	}
	if !valid([]byte("手机")) || !valid(bytes.Repeat([]byte("z"), limit)) {
		t.Fatal("valid text rejected")
	}
}
func TestHeaders(t *testing.T) {
	for _, h := range []string{ready, accepted, written, clipPrefix("9007199254740993:node", "100.64.0.1") + "2\r\n\r\n"} {
		if header(bufio.NewReader(strings.NewReader(h))) != h {
			t.Fatal(h)
		}
		for _, invalid := range []string{h + "unexpected", h[:len(h)-1], strings.Repeat("x", 516) + h} {
			if header(bufio.NewReader(strings.NewReader(invalid))) != "" {
				t.Fatal("malformed header")
			}
		}
	}
}

// Measure validation and duplicate suppression without network or Binder latency.
func BenchmarkClipboardFrame(b *testing.B) {
	frame := request(1, "node", strings.Repeat("x", limit))
	id := fmt.Sprintf("%032x", 1)
	q := queue{history: map[string]*job{id: {id: id}}}
	b.ReportAllocs()
	for b.Loop() {
		if q.enqueue(frame, nil) != "queued" {
			b.Fatal("rejected frame")
		}
	}
	b.ReportMetric(float64(len(frame)), "wire-B")
}

func TestReadFrame(t *testing.T) {
	frame := request(2, strings.Repeat("a", 96), strings.Repeat("x", limit))
	if !bytes.Equal(frame, readFrame(bufio.NewReaderSize(bytes.NewReader(frame), 1024))) {
		t.Fatal("maximum frame")
	}
	for _, bad := range [][]byte{frame[:35], frame[:len(frame)-1], append(frame, 0), request(2, "x", strings.Repeat("x", limit+1))} {
		if readFrame(bufio.NewReader(bytes.NewReader(bad))) != nil {
			t.Fatal("accepted malformed frame")
		}
	}
}

func TestStreamChanges(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	events := make(chan struct{}, 1)
	events <- struct{}{}
	writes := 0
	streamChanges(ctx, events, 0, func() bool {
		writes++
		if writes == 1 {
			events <- struct{}{}
			return true
		}
		return false
	})
	cancel()
	streamChanges(ctx, events, 0, func() bool { t.Fatal("write after disconnect"); return false })
	if writes != 2 {
		t.Fatal(writes)
	}
}

func TestInvalidJobID(t *testing.T) {
	var q queue
	for _, c := range []byte{'A', 'g', '/', 0} {
		frame := request(1, "node", "x")
		frame[2] = c
		if q.enqueue(frame, nil) != "invalid" {
			t.Fatal(c)
		}
	}
}
