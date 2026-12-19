package main

import (
	"crypto/rand"
	"strings"
	"testing"
	"time"
)

func pair(t *testing.T) (*engine, *engine) {
	x, err := suite.GenerateKeypair(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	y, err := suite.GenerateKeypair(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	return &engine{key: x, remote: y.Public, local: "1:pc", peer: "1:phone"}, &engine{key: y, remote: x.Public, local: "1:phone", peer: "1:pc"}
}

const mid = "0123456789abcdef0123456789abcdef"

func deliver(s string) string { return "IN " + strings.TrimPrefix(s, "WIRE ") }
func TestRoundTrip(t *testing.T) {
	a, b := pair(t)
	now := time.Now()
	hello := a.command("START "+mid, now)
	key := b.command(deliver(hello), now)
	if a.command(deliver(key), now) != "READY "+mid {
		t.Fatal("handshake")
	}
	if b.command(deliver(hello), now.Add(2*time.Second)) != "ERR" {
		t.Fatal("replay")
	}
	if b.dispatch([]string{b.local, "1:secondPC", "START " + mid}, now) != "ERR" {
		t.Fatal("accepted unpaired destination")
	}
	for _, p := range []string{"中文\n🌐", strings.Repeat("x", 262144)} {
		data := b64.EncodeToString([]byte(p))
		wire := a.command("DATA "+mid+" "+data, now)
		if b.command(deliver(wire), now.Add(121*time.Second)) != "ERR" {
			t.Fatal("expired")
		}
		if b.command(deliver(wire), now) != "WRITE "+mid+" "+data {
			t.Fatal("delivery")
		}
		ack := b.command("ACK "+mid+" UNVERIFIED", now)
		if b.command(deliver(wire), now) != ack {
			t.Fatal("duplicate")
		}
		if a.command(deliver(ack), now) != "RESULT "+mid+" UNVERIFIED" {
			t.Fatal("ack")
		}
		if a.command(deliver(ack), now) != "ERR" {
			t.Fatal("duplicate ack")
		}
	}
	if a.command("START "+mid, now) != "READY "+mid {
		t.Fatal("warm")
	}
	a.out.seq = limit
	if !strings.HasPrefix(a.command("START "+mid, now), "WIRE TBCLIP3|HELLO|") {
		t.Fatal("limit")
	}
	for _, d := range []int{1, 7, 31} {
		if !strings.HasPrefix(a.command("START "+mid, now.Add(time.Duration(d)*day)), "WIRE TBCLIP3|HELLO|") {
			t.Fatal("rotation")
		}
	}
}

func TestCrossedHandshakes(t *testing.T) {
	a, b := pair(t)
	now := time.Now()
	ha := a.command("START "+mid, now)
	hb := b.command("START "+mid, now)
	ka := a.command(deliver(hb), now)
	kb := b.command(deliver(ha), now)
	if a.command(deliver(kb), now) != "READY "+mid || b.command(deliver(ka), now) != "READY "+mid {
		t.Fatal("simultaneous handshake")
	}
	for _, direction := range [][2]*engine{{a, b}, {b, a}} {
		x, y := direction[0], direction[1]
		early := x.command("DATA "+mid+" YQ==", now)
		late := x.command("DATA "+mid+" Yg==", now)
		if y.command(deliver(late), now) != "WRITE "+mid+" Yg==" || y.command(deliver(early), now) != "ERR" {
			t.Fatal("out of order")
		}
		ack := y.command("ACK "+mid+" WRITTEN", now)
		if x.command(deliver(ack), now) != "RESULT "+mid+" WRITTEN" {
			t.Fatal("receipt")
		}
	}
}

func TestLifetimeAndIdentity(t *testing.T) {
	now := time.Now()
	for _, age := range []time.Duration{day - time.Second, day, 7 * day, 31 * day} {
		a, b := pair(t)
		hello := a.command("START "+mid, now)
		key := b.command(deliver(hello), now)
		if a.command(deliver(key), now) != "READY "+mid {
			t.Fatal("setup")
		}
		ready := a.command("START "+mid, now.Add(age)) == "READY "+mid
		if ready != (age < day) {
			t.Fatalf("age %v", age)
		}
	}
	a, b := pair(t)
	hello := a.command("START "+mid, now)
	key := b.command(deliver(hello), now)
	if a.command(deliver(key), now.Add(30*time.Second)) != "ERR" {
		t.Fatal("handshake deadline")
	}
	if a.command("DATA "+mid+" YQ==", now) != "ERR" {
		t.Fatal("no session")
	}
	_, other := pair(t)
	if other.command(deliver(hello), now) != "ERR" {
		t.Fatal("unpaired identity")
	}
	if b.command(deliver(strings.Replace(hello, "1:pc", "1:other", 1)), now) != "ERR" {
		t.Fatal("wrong source")
	}
	if text([]byte{0}) || text([]byte{255}) || text(make([]byte, 262145)) {
		t.Fatal("invalid text")
	}
}
