// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"mime"
	"mime/multipart"
	"strings"
	"testing"
	"testing/synctest"
	"time"
)

func TestFileBody(t *testing.T) {
	id, name, content := fmt.Sprintf("%032x", 1), "报告 100%.txt", "a\x00b"
	r, size, typ, escaped, err := fileBody(id, "peer", name, int64(len(content)), strings.NewReader(content))
	if err != nil {
		t.Fatal(err)
	}
	_, params, err := mime.ParseMediaType(typ)
	if err != nil {
		t.Fatal(err)
	}
	all, err := io.ReadAll(r)
	if err != nil || int64(len(all)) != size {
		t.Fatalf("framing length: %d/%d, %v", len(all), size, err)
	}
	m := multipart.NewReader(strings.NewReader(string(all)), params["boundary"])
	p, err := m.NextPart()
	if err != nil || p.Header.Get("Content-Type") != "application/json" {
		t.Fatal("manifest missing", err)
	}
	var manifest []struct {
		ID, Name, PeerID string
		DeclaredSize     int64
	}
	if err = json.NewDecoder(p).Decode(&manifest); err != nil || len(manifest) != 1 ||
		manifest[0].ID != id || manifest[0].Name != escaped || manifest[0].PeerID != "peer" || manifest[0].DeclaredSize != int64(len(content)) {
		t.Fatalf("manifest %+v: %v", manifest, err)
	}
	p, err = m.NextPart()
	if err != nil || p.FileName() != escaped {
		t.Fatal("filename mismatch", err)
	}
	b, err := io.ReadAll(p)
	if err != nil || string(b) != content {
		t.Fatalf("payload: %q %v", b, err)
	}
	if _, err = m.NextPart(); err != io.EOF {
		t.Fatal("missing end boundary", err)
	}
	r, _, _, _, _ = fileBody(id, "peer", name, 5, strings.NewReader("x"))
	if _, err = io.ReadAll(r); err != io.ErrUnexpectedEOF {
		t.Fatal("truncated body must fail", err)
	}
}

func TestFileCancellation(t *testing.T) {
	var f fileTransfers
	id := fmt.Sprintf("%032x", 1)
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	if !f.begin(id, cancel) || f.begin(id, cancel) {
		t.Fatal("duplicate active ID")
	}
	f.stop(id)
	select {
	case <-ctx.Done():
	case <-time.After(time.Second):
		t.Fatal("cancel did not reach upload")
	}
	f.end(id)
	if f.begin(id, cancel) {
		t.Fatal("replay accepted")
	}
	late := fmt.Sprintf("%032x", 2)
	f.stop(late)
	if f.begin(late, cancel) {
		t.Fatal("cancel before header lost")
	}
}

func TestQueueCancellation(t *testing.T) {
	var q queue
	id := func(n int) string { return fmt.Sprintf("%032x", n) }
	started := make(chan struct{})
	sender := func(j *job) receipt {
		if j.id == id(1) {
			close(started)
			<-j.ctx.Done()
			return unconfirmedReceipt
		}
		if j.id == id(2) || j.id == id(3) {
			t.Error("cancelled waiting job ran")
		}
		return writtenReceipt
	}
	q.enqueue(frame(1, "peer", "active"), sender)
	<-started
	q.enqueue(frame(2, "peer", "waiting"), sender)
	if q.cancel(id(2)) != "done 3" || q.cancel(id(3)) != "done 3" {
		t.Fatal("pending/early cancel")
	}
	if q.enqueue(frame(3, "peer", "late"), sender) != "queued" || q.status(id(3)) != "done 3" {
		t.Fatal("late enqueue replayed")
	}
	q.enqueue(frame(4, "peer", "next"), sender)
	if q.cancel(id(1)) != "done 4" {
		t.Fatal("active cancel must retain uncertainty")
	}
	if q.status(id(4)) != "done 1" || q.cancel(id(4)) != "done 1" {
		t.Fatal("completed receipt changed")
	}
}

// Cancellation before the 100 Continue handshake prevents the payload;
// cancellation after body write cannot honestly promise non-delivery.
type cancelledWire struct {
	*strings.Reader
	cancel     context.CancelFunc
	writes, at int
}

func (w *cancelledWire) Write(p []byte) (int, error) {
	w.writes++
	if w.writes == w.at {
		w.cancel()
	}
	return len(p), nil
}

func TestTextCancellationBoundary(t *testing.T) {
	for _, tc := range []struct {
		at   int
		want receipt
	}{
		{1, cancelledReceipt}, {2, unconfirmedReceipt},
	} {
		ctx, cancel := context.WithCancel(context.Background())
		wire := &cancelledWire{Reader: strings.NewReader(ready), cancel: cancel, at: tc.at}
		got := sendText(ctx, wire, "user:node", "100.64.0.1", []byte("text"), func() bool { return true })
		cancel()
		if got != tc.want || wire.writes != tc.at {
			t.Fatalf("cancel at %d: receipt=%d writes=%d", tc.at, got, wire.writes)
		}
	}
}

func TestUploadActivity(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		ctx, cancel := context.WithTimeout(context.Background(), 24*time.Hour)
		defer cancel()
		idle := time.AfterFunc(5*time.Minute, cancel)
		defer idle.Stop()
		source := activeReader{strings.NewReader(strings.Repeat("x", 20)), idle}
		for range 20 {
			time.Sleep(4 * time.Minute)
			if n, err := source.Read(make([]byte, 1)); n != 1 || err != nil || ctx.Err() != nil {
				t.Fatal("active transfer interrupted", n, err, ctx.Err())
			}
		}
		time.Sleep(5 * time.Minute)
		synctest.Wait()
		if ctx.Err() == nil {
			t.Fatal("idle upload did not expire")
		}
	})
}
