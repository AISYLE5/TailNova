// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"bytes"
	"context"
	"encoding/json"
	"io"
	"mime/multipart"
	"net/textproto"
	"net/url"
	"sync"
	"time"
)

func transferID(id string) bool { return validHexID(id, 32) }

// Native Taildrop multipart requests accept a manifest with a caller-provided
// transfer ID. Stream one file without buffering it or guessing which of the
// daemon's outgoing notifications belongs to this request.
func fileBody(id, peer, name string, size int64, body io.Reader) (io.Reader, int64, string, string, error) {
	var framing bytes.Buffer
	m := multipart.NewWriter(&framing)
	manifest, err := m.CreatePart(textproto.MIMEHeader{"Content-Type": {"application/json"}})
	if err != nil {
		return nil, 0, "", "", err
	}
	escaped := url.PathEscape(name)
	entry := struct {
		ID, PeerID, Name string
		DeclaredSize     int64
	}{id, peer, escaped, size}
	if err = json.NewEncoder(manifest).Encode([]any{entry}); err != nil {
		return nil, 0, "", "", err
	}
	if _, err = m.CreateFormFile("file", escaped); err != nil {
		return nil, 0, "", "", err
	}
	head := framing.Len()
	if err = m.Close(); err != nil {
		return nil, 0, "", "", err
	}
	data := framing.Bytes()
	stream := io.MultiReader(bytes.NewReader(data[:head]), &exactFileReader{LimitedReader: io.LimitedReader{R: body, N: size}}, bytes.NewReader(data[head:]))
	return stream, int64(len(data)) + size, m.FormDataContentType(), escaped, nil
}

// An incomplete source must not turn into a valid, shorter MIME part.
type exactFileReader struct{ io.LimitedReader }

func (r *exactFileReader) Read(p []byte) (int, error) {
	n, err := r.LimitedReader.Read(p)
	if err == io.EOF && r.N > 0 {
		err = io.ErrUnexpectedEOF
	}
	return n, err
}

// A cancellation that races the file header is remembered. Completed IDs are
// also rejected, so closing a channel never makes the same file request replayable.
type fileTransfers struct {
	sync.Mutex
	active map[string]context.CancelFunc
	closed map[string]time.Time
}

func (f *fileTransfers) remember(id string) {
	if f.closed == nil {
		f.closed = make(map[string]time.Time)
	}
	now := time.Now()
	var oldest string
	for key, at := range f.closed {
		if now.Sub(at) >= 10*time.Minute {
			delete(f.closed, key)
			continue
		}
		if oldest == "" || at.Before(f.closed[oldest]) {
			oldest = key
		}
	}
	if len(f.closed) >= 64 && oldest != "" {
		delete(f.closed, oldest)
	}
	f.closed[id] = now
}

func (f *fileTransfers) begin(id string, cancel context.CancelFunc) bool {
	f.Lock()
	defer f.Unlock()
	if !transferID(id) || f.active[id] != nil || (!f.closed[id].IsZero() && time.Since(f.closed[id]) < 10*time.Minute) {
		return false
	}
	if f.active == nil {
		f.active = make(map[string]context.CancelFunc)
	}
	f.active[id] = cancel
	return true
}

func (f *fileTransfers) end(id string) {
	f.Lock()
	defer f.Unlock()
	delete(f.active, id)
	f.remember(id)
}

func (f *fileTransfers) stop(id string) {
	f.Lock()
	cancel := f.active[id]
	f.remember(id)
	f.Unlock()
	if cancel != nil {
		cancel()
	}
}

// Activity comes from local pipe reads and validated peer progress. The
// parent context independently bounds the total lifetime of a transfer.
type activeReader struct {
	io.Reader
	idle *time.Timer
}

func (r activeReader) Read(p []byte) (int, error) {
	n, err := r.Reader.Read(p)
	if n > 0 {
		r.idle.Reset(5 * time.Minute)
	}
	return n, err
}
