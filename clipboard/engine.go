// SPDX-License-Identifier: BSD-3-Clause
// One serialized engine per local profile. See docs/DEVELOPMENT.md#tbclip3.
package main

import (
	"bytes"
	"crypto/rand"
	"encoding/base64"
	"encoding/hex"
	"fmt"
	"regexp"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/flynn/noise"
)

var suite = noise.NewCipherSuite(noise.DH25519, noise.CipherAESGCM, noise.HashSHA256)
var idPattern = regexp.MustCompile("^[a-f0-9]{32}$")
var nodePattern = regexp.MustCompile("^[1-9][0-9]{0,19}:[A-Za-z0-9_-]{1,96}$")
var b64 = base64.StdEncoding.Strict()

const limit = 10000
const day = 24 * time.Hour

type channel struct {
	id              string
	birth           time.Time
	data, ack       noise.Cipher
	seq             uint64
	lastID, receipt string
}

func (c *channel) live(now time.Time) bool {
	return c != nil && !now.Before(c.birth) && now.Sub(c.birth) < day && now.Unix()-c.birth.Unix() < 86400
}

type exchange struct {
	state   *noise.HandshakeState
	sid, id string
	at      time.Time
}
type engine struct {
	local, peer string
	key         noise.DHKey
	remote      []byte
	out, in     *channel
	hello       *exchange
	lastHello   time.Time
	seen        map[string]time.Time
}

func (e *engine) start(init bool, head string) (*noise.HandshakeState, error) {
	return noise.NewHandshakeState(noise.Config{CipherSuite: suite, Pattern: noise.HandshakeKK, Initiator: init,
		StaticKeypair: e.key, PeerStatic: e.remote, Prologue: []byte(head)})
}
func (e *engine) header(kind, sid, id string, n uint64, t time.Time) string {
	return fmt.Sprintf("TBCLIP3|%s|%s|%s|%d|%d|%s|%s|", kind, sid, id, n, t.UnixMilli(), e.local, e.peer)
}
func wire(head string, body []byte) string { return "WIRE " + head + b64.EncodeToString(body) }
func status(s string) bool {
	return s == "WRITTEN" || s == "UNVERIFIED" || s == "REJECTED" || s == "EXPIRED"
}
func text(p []byte) bool {
	return len(p) > 0 && len(p) <= 262144 && utf8.Valid(p) && bytes.IndexByte(p, 0) < 0
}

func (e *engine) command(line string, t time.Time) string {
	if !e.out.live(t) {
		e.out = nil
	}
	if !e.in.live(t) {
		e.in = nil
	}
	if e.hello != nil && t.Sub(e.hello.at) >= 30*time.Second {
		e.hello = nil
	}
	f := strings.SplitN(line, " ", 3)
	if len(f) == 2 && f[0] == "IN" {
		return e.receive(f[1], t)
	}
	if len(f) < 2 || !idPattern.MatchString(f[1]) {
		return "ERR"
	}
	id := f[1]
	switch f[0] {
	case "RESET":
		e.out = nil
		e.hello = nil
		return "OK"
	case "START":
		if e.out != nil && e.out.seq < limit {
			return "READY " + id
		}
		var random [16]byte
		rand.Read(random[:])
		sid := hex.EncodeToString(random[:])
		h := e.header("HELLO", sid, id, 0, t)
		hs, err := e.start(true, h)
		if err != nil {
			return "ERR"
		}
		b, _, _, err := hs.WriteMessage(nil, []byte(h))
		if err != nil {
			return "ERR"
		}
		e.hello = &exchange{hs, sid, id, t}
		return wire(h, b)
	case "DATA":
		c := e.out
		if len(f) != 3 || c == nil || c.seq >= limit {
			return "ERR"
		}
		p, err := b64.DecodeString(f[2])
		if err != nil || !text(p) {
			return "ERR"
		}
		c.seq++
		c.lastID = id
		h := e.header("DATA", c.id, id, c.seq, t)
		return wire(h, c.data.Encrypt(nil, c.seq, []byte(h), p))
	case "ACK":
		c := e.in
		if len(f) != 3 || c == nil || id != c.lastID || c.receipt != "" || !status(f[2]) {
			return "ERR"
		}
		h := e.header("ACK", c.id, id, c.seq, t)
		c.receipt = wire(h, c.ack.Encrypt(nil, c.seq, []byte(h), []byte(f[2])))
		return c.receipt
	}
	return "ERR"
}
func (e *engine) receive(raw string, t time.Time) string {
	if len(raw) > 350000 {
		return "ERR"
	}
	f := strings.SplitN(raw, "|", 9)
	if len(f) != 9 || f[0] != "TBCLIP3" || !idPattern.MatchString(f[2]) || !idPattern.MatchString(f[3]) || f[6] != e.peer || f[7] != e.local {
		return "ERR"
	}
	sid, id := f[2], f[3]
	n, err := strconv.ParseUint(f[4], 10, 64)
	if err != nil || n > limit || strconv.FormatUint(n, 10) != f[4] {
		return "ERR"
	}
	stamp, err := strconv.ParseInt(f[5], 10, 64)
	if err != nil || stamp < t.UnixMilli()-120000 || stamp > t.UnixMilli()+15000 || strconv.FormatInt(stamp, 10) != f[5] {
		return "ERR"
	}
	h := raw[:len(raw)-len(f[8])]
	b, err := b64.DecodeString(f[8])
	if err != nil || b64.EncodeToString(b) != f[8] {
		return "ERR"
	}
	switch f[1] {
	case "HELLO":
		if n != 0 || len(b) > 1024 || t.Sub(e.lastHello) < time.Second || stamp < t.UnixMilli()-30000 {
			return "ERR"
		}
		e.lastHello = t
		if e.seen == nil {
			e.seen = map[string]time.Time{}
		}
		for k, at := range e.seen {
			if t.Sub(at) > 2*time.Minute {
				delete(e.seen, k)
			}
		}
		if _, exists := e.seen[sid]; exists {
			return "ERR"
		}
		hs, err := e.start(false, h)
		if err != nil {
			return "ERR"
		}
		p, _, _, err := hs.ReadMessage(nil, b)
		if err != nil || string(p) != h {
			return "ERR"
		}
		reply := e.header("KEY", sid, id, 0, t)
		msg, d, a, err := hs.WriteMessage(nil, []byte(reply))
		if err != nil {
			return "ERR"
		}
		e.seen[sid] = t
		e.in = &channel{id: sid, birth: t, data: d.Cipher(), ack: a.Cipher()}
		return wire(reply, msg)
	case "KEY":
		x := e.hello
		if n != 0 || len(b) > 1024 || x == nil || sid != x.sid || id != x.id {
			return "ERR"
		}
		p, d, a, err := x.state.ReadMessage(nil, b)
		if err != nil || string(p) != h {
			return "ERR"
		}
		e.out = &channel{id: sid, birth: x.at, data: d.Cipher(), ack: a.Cipher()}
		e.hello = nil
		return "READY " + id
	case "DATA":
		c := e.in
		if c == nil || c.id != sid || n == 0 || n < c.seq {
			return "ERR"
		}
		p, err := c.data.Decrypt(nil, n, []byte(h), b)
		if err != nil || !text(p) {
			return "ERR"
		}
		if n == c.seq {
			if id == c.lastID && c.receipt != "" {
				return c.receipt
			}
			return "ERR"
		}
		c.seq = n
		c.lastID = id
		c.receipt = ""
		return "WRITE " + id + " " + b64.EncodeToString(p)
	case "ACK":
		c := e.out
		if c == nil || c.id != sid || n == 0 || n != c.seq || id != c.lastID {
			return "ERR"
		}
		p, err := c.ack.Decrypt(nil, n, []byte(h), b)
		if err != nil || !status(string(p)) {
			return "ERR"
		}
		c.lastID = ""
		return "RESULT " + id + " " + string(p)
	}
	return "ERR"
}
