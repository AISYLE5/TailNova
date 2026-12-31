// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"context"
	"errors"
)

var errTailNovaInboxChanged = errors.New("TailNova inbox account changed")

// A Taildrop manager owns a particular profile's file storage. Never issue a
// name-only delete against a newer manager after validating an older account.
func (e *Extension) tailnovaInbox(account string) *manager {
	e.mu.Lock()
	defer e.mu.Unlock()
	if account == "" || e.tailnovaInboxAccount != account {
		return nil
	}
	return e.manager()
}

func (e *Extension) awaitTailNovaInbox(ctx context.Context, account string, mgr *manager, revision uint64) error {
	ready := func() (bool, error) {
		if e.tailnovaInbox(account) != mgr {
			return false, errTailNovaInboxChanged
		}
		page, err := mgr.tailnovaPage("", 0, 1)
		if revision != 0 {
			return page.Revision != revision, err
		}
		return page.Incomplete || len(page.Items) > 0, err
	}
	for {
		if ok, err := ready(); ok || err != nil {
			return err
		}
		if err := ctx.Err(); err != nil {
			return err
		}
		got, cancel := context.WithCancel(ctx)
		waiter := e.addFileWaiter(cancel)
		ok, err := ready()
		if err == nil && !ok {
			<-got.Done()
		}
		e.removeFileWaiter(waiter)
		cancel()
		if ok || err != nil {
			return err
		}
	}
}
