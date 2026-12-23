// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"sync/atomic"
	"tailscale.com/types/logger"
	"testing"
	"time"
)

// Link the production supervisor without starting a real tunnel on the test host.
func babysitProc(context.Context, []string, logger.Logf) { panic("unexpected real tunnel request") }

func TestTailNovaHandoff(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	var allow atomic.Bool
	ticks := make(chan time.Time)
	checked := make(chan bool, 8)
	started, ended := make(chan struct{}, 8), make(chan struct{}, 8)
	finished := make(chan struct{})
	var active atomic.Int32
	run := func(ctx context.Context) {
		if active.Add(1) != 1 {
			t.Error("overlapping private workers")
		}
		started <- struct{}{}
		<-ctx.Done()
		active.Add(-1)
		ended <- struct{}{}
	}
	go func() {
		defer close(finished)
		tailnovaSupervise(ctx, ticks, func() bool { v := allow.Load(); checked <- v; return v }, run)
	}()
	wait := func(ch <-chan struct{}) {
		t.Helper()
		select {
		case <-ch:
		case <-time.After(3 * time.Second):
			t.Fatal("transition timed out")
		}
	}
	check := func(want bool) {
		t.Helper()
		select {
		case v := <-checked:
			if v != want {
				t.Fatal("wrong policy")
			}
		case <-time.After(3 * time.Second):
			t.Fatal("no observation")
		}
	}
	check(false) // official active at boot: no private tunnel
	select {
	case <-started:
		t.Fatal("private tunnel started alongside official")
	default:
	}
	for i := 0; i < 2; i++ {
		allow.Store(true)
		ticks <- time.Now()
		check(true)
		wait(started)
		ticks <- time.Now()
		check(true) // steady state cannot duplicate a worker
		allow.Store(false)
		ticks <- time.Now()
		check(false)
		wait(ended)
	}
	cancel()
	wait(finished)
	if active.Load() != 0 {
		t.Fatal("worker leaked")
	}
}
