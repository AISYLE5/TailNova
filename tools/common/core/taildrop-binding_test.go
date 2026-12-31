// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"context"
	"errors"
	"testing"
)

func TestTailNovaInboxBinding(t *testing.T) {
	var e Extension
	first, next := &manager{}, &manager{}
	e.tailnovaInboxAccount = "1:first"
	e.mgr.Store(first)
	if e.tailnovaInbox("1:first") != first || e.tailnovaInbox("1:next") != nil || e.tailnovaInbox("") != nil {
		t.Fatal("unexpected manager binding")
	}
	e.mu.Lock()
	e.tailnovaInboxAccount = "1:next"
	e.mgr.Store(next)
	e.mu.Unlock()
	if e.tailnovaInbox("1:first") != nil || e.tailnovaInbox("1:next") != next {
		t.Fatal("prior account reused replacement manager")
	}
	if err := e.awaitTailNovaInbox(context.Background(), "1:first", first, 0); !errors.Is(err, errTailNovaInboxChanged) {
		t.Fatalf("stale waiter not cancelled: %v", err)
	}
}
