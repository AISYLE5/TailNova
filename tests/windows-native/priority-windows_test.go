// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"fmt"
	"golang.org/x/sys/windows/registry"
	"os"
	"sync/atomic"
	"tailscale.com/types/logger"
	"testing"
	"time"
)

func babysitProc(context.Context, []string, logger.Logf) { panic("unexpected actual daemon") }
func TestTailNovaHandoff(t *testing.T) {
	keyName := fmt.Sprintf(`Software\TailNovaRegistryFixture-%d-%d`, os.Getpid(), time.Now().UnixNano())
	key, _, e := registry.CreateKey(registry.CURRENT_USER, keyName, registry.ALL_ACCESS)
	if e != nil {
		t.Fatal(e)
	}
	defer registry.DeleteKey(registry.CURRENT_USER, keyName)
	defer key.Close()
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	var allowed atomic.Bool
	wait := func(ch <-chan struct{}) {
		t.Helper()
		select {
		case <-ch:
		case <-time.After(5 * time.Second):
			t.Fatal("transition timed out")
		}
	}
	denied := make(chan struct{})
	go func() {
		defer close(denied)
		tailnovaWatchCore(ctx, key, allowed.Load, func(context.Context) { t.Error("started while official enabled") })
	}()
	wait(denied)
	allowed.Store(true)
	started, ended, done := make(chan struct{}), make(chan struct{}), make(chan struct{})
	go func() {
		defer close(done)
		tailnovaWatchCore(ctx, key, allowed.Load, func(child context.Context) { close(started); <-child.Done(); close(ended) })
	}()
	wait(started)
	allowed.Store(false)
	if e := key.SetDWordValue("Start", 2); e != nil {
		t.Fatal(e)
	}
	wait(ended)
	wait(done)
	// Re-disabling official must not restart a stopped private service.
	allowed.Store(true)
	if e := key.SetDWordValue("Start", 4); e != nil {
		t.Fatal(e)
	}
}
