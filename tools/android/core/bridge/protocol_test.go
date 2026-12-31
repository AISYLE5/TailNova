// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bufio"
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"strings"
	"testing"
	"time"
)

func frame(id int, peer, text string) []byte {
	peer = strings.Repeat("a", 32) + "|1:local|1:" + peer
	b := binary.BigEndian.AppendUint16(nil, 32)
	b = append(b, fmt.Sprintf("%032x", id)...)
	b = binary.BigEndian.AppendUint16(b, uint16(len(peer)))
	b = append(b, peer...)
	b = binary.BigEndian.AppendUint32(b, uint32(len(text)))
	return append(b, text...)
}

func TestQueue(t *testing.T) {
	var q queue
	gate := make(chan struct{})
	sent := make(chan string, 8)
	send := func(j *job) receipt {
		<-gate
		sent <- string(j.text)
		if j.target == "node" {
			return writtenReceipt
		}
		return failedReceipt
	}
	for i := range 8 {
		if got := q.enqueue(frame(i, "node", fmt.Sprint(i)), send); got != "queued" {
			t.Fatalf("enqueue %d: %s", i, got)
		}
	}
	if got := q.enqueue(frame(8, "node", "busy"), send); got != "busy" {
		t.Fatalf("full queue: %s", got)
	}
	if got := q.enqueue(frame(1, "node", "duplicate"), send); got != "invalid" {
		t.Fatalf("duplicate id: %s", got)
	}
	if got := q.enqueue(frame(1, "node", "1"), send); got != "queued" {
		t.Fatal("same id and body must be idempotent", got)
	}
	close(gate)
	for i := range 8 {
		if got := q.status(fmt.Sprintf("%032x", i)); got != "done 1" {
			t.Fatalf("status %d: %s", i, got)
		}
		if got := <-sent; got != fmt.Sprint(i) {
			t.Fatalf("delivery %d: got %s", i, got)
		}
	}
	if q.status("missing") != "unknown" {
		t.Fatal("missing job")
	}
	q.Lock()
	for _, j := range q.history {
		if j.text != nil {
			t.Error("finished job retained its body")
		}
		j.finished = time.Now().Add(-11 * time.Minute)
	}
	q.Unlock()
	if q.status(fmt.Sprintf("%032x", 0)) != "unknown" {
		t.Fatal("expired job still reported")
	}
	if q.enqueue(frame(9, "node", "hello"), func(*job) receipt { return acceptedReceipt }) != "queued" ||
		q.status(fmt.Sprintf("%032x", 9)) != "done 2" {
		t.Fatal("accepted receipt lost")
	}
}

func TestReject(t *testing.T) {
	var q queue
	bad := [][]byte{nil, []byte("%%%"), frame(1, "", "x"), frame(2, "a/b", "x"), frame(3, "b", "\x00"),
		frame(4, "c", "\xff"), frame(5, "n", strings.Repeat("x", limit+1))}
	for _, c := range []byte{'A', 'g', '/', 0} {
		f := frame(1, "node", "x")
		f[2] = c
		bad = append(bad, f)
	}
	for i, input := range bad {
		if got := q.enqueue(input, nil); got != "invalid" {
			t.Fatalf("case %d: got %q", i, got)
		}
	}
	if !valid([]byte("手机")) || !valid(bytes.Repeat([]byte("z"), limit)) {
		t.Fatal("valid text rejected")
	}
	if valid(nil) || valid(bytes.Repeat([]byte("z"), limit+1)) {
		t.Fatal("invalid text accepted")
	}
}

func TestHeaders(t *testing.T) {
	for _, h := range []string{ready, accepted, written, clipPrefix("9007199254740993:node", "100.64.0.1") + "2\r\n\r\n"} {
		if header(bufio.NewReader(strings.NewReader(h))) != h {
			t.Fatalf("header round trip: %q", h)
		}
		for _, invalid := range []string{h + "unexpected", h[:len(h)-1], strings.Repeat("x", 516) + h} {
			if header(bufio.NewReader(strings.NewReader(invalid))) != "" {
				t.Fatalf("malformed header accepted: %.32q", invalid)
			}
		}
	}
}

func TestReadFrame(t *testing.T) {
	data := frame(2, strings.Repeat("a", 96), strings.Repeat("x", limit))
	if !bytes.Equal(data, readFrame(bufio.NewReaderSize(bytes.NewReader(data), 1024))) {
		t.Fatal("maximum frame")
	}
	for _, bad := range [][]byte{data[:35], data[:len(data)-1], append(data, 0), frame(2, "x", strings.Repeat("x", limit+1))} {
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
		t.Fatalf("writes = %d, want 2", writes)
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

func TestBoundTarget(t *testing.T) {
	session, account, peer, id, ok := boundTarget(strings.Repeat("a", 32) + "|1:local|2:foreign")
	if !ok || session != strings.Repeat("a", 32) || account != "1:local" || peer != "2:foreign" || id != "foreign" {
		t.Fatal(account, peer, id, ok)
	}
	for _, bad := range []string{"node", "1:local|1:local", "01:local|2:foreign", "0:local|2:foreign", "1:local|2:bad/path", "1:local|2:n|x", "18446744073709551616:local|2:n"} {
		if _, _, _, _, ok := boundTarget(strings.Repeat("a", 32) + "|" + bad); ok {
			t.Fatal("accepted", bad)
		}
	}
}
