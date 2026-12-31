// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"crypto/sha256"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"time"

	"tailscale.com/tnstate"
)

const receiptRoot = home + "/receipts-v4"

type inboxScope struct{ account, session string }

func (s *service) deliveryScope() inboxScope {
	if !wanted() {
		return inboxScope{}
	}
	st, _, session := s.lb.TailNovaStatusSnapshot(false, false)
	account := tnstate.Identity(st)
	if st == nil || st.BackendState != "Running" || !validExpectedAccount(account) || !validPolicySession(session) {
		return inboxScope{}
	}
	return inboxScope{account, session}
}
func (s *service) scopeValid(scope inboxScope) bool {
	return wanted() && scope.account != "" && s.lb.TailNovaSessionMatches(scope.account, scope.session, true)
}

func accountReceipts(id string) string {
	return fmt.Sprintf("%s/%x", receiptRoot, sha256.Sum256([]byte(id)))
}

func prepareAccountReceipts(id string) (string, error) {
	dir := accountReceipts(id)
	if st, e := os.Stat(dir); e == nil && st.IsDir() {
		return dir, nil
	} else if e != nil && !os.IsNotExist(e) {
		return "", e
	}
	if err := os.MkdirAll(dir, 0700); err != nil {
		return "", err
	}
	if err := syncDirectory(home); err != nil {
		return "", err
	}
	if err := syncDirectory(receiptRoot); err != nil {
		return "", err
	}
	return dir, nil
}

const maxDeliveryRetries = 6

// The single core event subscriber calls deliver. An active drain coalesces
// any new event. Only failed work schedules a bounded exponential retry;
// healthy idle state has no timer and no directory polling.
func (s *service) deliver(_ bool) { s.requestDelivery(false) }

func (s *service) requestDelivery(restart bool) {
	current := s.deliveryScope()
	s.delivery.Lock()
	if s.delivery.retryTimer != nil {
		s.delivery.retryTimer.Stop()
		s.delivery.retryTimer = nil
	}
	s.delivery.retryCount = 0
	if s.delivery.active {
		s.delivery.again = true
		if s.delivery.cancel != nil && (restart || current != s.delivery.scope) {
			s.delivery.cancel()
		}
		s.delivery.Unlock()
		return
	}
	s.delivery.active = true
	s.delivery.Unlock()
	go s.deliveryLoop(inboxScope{}, "")
}

func (s *service) deliveryLoop(pinned inboxScope, only string) {
	for {
		scope := pinned
		if scope.account == "" {
			scope = s.deliveryScope()
		}
		ctx, cancel := context.WithCancel(context.Background())
		s.delivery.Lock()
		s.delivery.scope, s.delivery.cancel = scope, cancel
		// A change coalesced before we installed this cancellation handle
		// cannot leave a stale account running: revalidate immediately.
		if !s.scopeValid(scope) {
			cancel()
		}
		s.delivery.Unlock()
		count, failed := s.drain(ctx, scope, only)
		cancel()
		s.notifyDelivery(count, failed)
		s.delivery.Lock()
		s.delivery.cancel = nil
		if s.delivery.again {
			s.delivery.again = false
			s.delivery.retryCount = 0
			pinned, only = inboxScope{}, ""
			s.delivery.Unlock()
			continue
		}
		s.delivery.active = false
		if failed && s.scopeValid(scope) && s.delivery.retryCount < maxDeliveryRetries {
			delay := 5 * time.Second << s.delivery.retryCount
			if delay > 2*time.Minute {
				delay = 2 * time.Minute
			}
			s.delivery.retryCount++
			var timer *time.Timer
			timer = time.AfterFunc(delay, func() {
				s.delivery.Lock()
				if s.delivery.retryTimer != timer {
					s.delivery.Unlock()
					return
				}
				s.delivery.retryTimer = nil
				if s.delivery.active || !s.scopeValid(scope) {
					s.delivery.Unlock()
					return
				}
				s.delivery.active = true
				s.delivery.Unlock()
				s.deliveryLoop(scope, only)
			})
			s.delivery.retryTimer = timer
		}
		s.delivery.Unlock()
		return
	}
}

// User retry never clears an ambiguous receipt; it requests an exact live
// generation to be recovered by the same transaction state machine.
func (s *service) retryDelivery(scope inboxScope, id string) error {
	if !validInboxID(id) || !s.scopeValid(scope) {
		return os.ErrPermission
	}
	s.delivery.Lock()
	if s.delivery.active {
		s.delivery.Unlock()
		return fmt.Errorf("delivery busy")
	}
	if s.delivery.retryTimer != nil {
		s.delivery.retryTimer.Stop()
		s.delivery.retryTimer = nil
	}
	s.delivery.retryCount = 0
	s.delivery.active = true
	s.delivery.Unlock()
	go s.deliveryLoop(scope, id)
	return nil
}

func (s *service) drain(parent context.Context, scope inboxScope, only string) (int, bool) {
	if !s.scopeValid(scope) {
		return 0, false
	}
	validate := func() error {
		if parent.Err() != nil || !s.scopeValid(scope) {
			return os.ErrPermission
		}
		return nil
	}
	ctx, cancel := context.WithTimeout(parent, 24*time.Hour)
	defer cancel()
	receipts := accountReceipts(scope.account)
	failed := false
	if err := retireCommittedReceipts(receipts, only, func(id string) error {
		if err := validate(); err != nil {
			return err
		}
		ackCtx, stop := context.WithTimeout(ctx, 10*time.Second)
		defer stop()
		return s.deleteBoundWaitingFile(ackCtx, scope, id)
	}); err != nil {
		fmt.Fprintln(os.Stderr, "Taildrop receipt retirement:", err)
		failed = true
	}
	count := 0
	cursor := ""
	for {
		if validate() != nil {
			return count, false
		}
		listCtx, stop := context.WithTimeout(ctx, 30*time.Second)
		page, err := s.boundWaitingPage(listCtx, scope, cursor)
		stop()
		if err != nil {
			if validate() != nil {
				return count, false
			}
			fmt.Fprintln(os.Stderr, "Taildrop list:", err)
			return count, true
		}
		received, hadFailure := s.drainPage(ctx, scope, only, page.Items, validate)
		count += received
		failed = failed || hadFailure || page.Incomplete
		if page.Next == "" {
			return count, failed
		}
		cursor = page.Next
	}
}

func (s *service) drainPage(ctx context.Context, scope inboxScope, only string, items []waitingDelivery, validate func() error) (int, bool) {
	if len(items) == 0 {
		return 0, false
	}
	receipts, err := prepareAccountReceipts(scope.account)
	if err != nil {
		return 0, true
	}
	dst, err := os.OpenRoot("/storage")
	if err != nil {
		return 0, true
	}
	defer dst.Close()
	var dir string
	var dirErr error
	count := 0
	failed := false
	for _, item := range items {
		if only != "" && item.ID != only {
			continue
		}
		if validate() != nil {
			return count, false
		}
		if !validWaitingName(item.Name) {
			failed = true
			fmt.Fprintln(os.Stderr, "Taildrop invalid filename:", item.Name)
			continue
		}
		record := receiptPath(receipts, item.ID)
		// A previously committed item can be acknowledged without downloading
		// another copy; a prepared record can complete a verified rename.
		prior, _ := loadInboxReceipt(record)
		done, err := recoverInbox(dst, record, item, validate, inboxHooks{})
		if err != nil && prior.Phase == prepared && validate() == nil {
			saved, e := readReceiveSetting(home + "/taildrop.dir")
			desired, e2 := storageRelative(receivePath(saved))
			// A user-selected new destination or explicit exact-ID retry is
			// authorization to copy again. Never remove an uncertain prior copy.
			if e == nil && e2 == nil && (desired != filepath.Dir(prior.Temp) || only == item.ID) {
				err = clearReceipt(record)
				done = false
			}
		}
		if err != nil {
			if validate() != nil {
				return count, false
			}
			fmt.Fprintln(os.Stderr, "Taildrop recovery:", err)
			failed = true
			continue
		}
		if done && prior.Phase == prepared {
			count++
		}
		if !done {
			if dir == "" && dirErr == nil {
				var saved string
				saved, dirErr = readReceiveSetting(home + "/taildrop.dir")
				if dirErr == nil {
					dir, dirErr = prepareReceiveDir(dst, saved)
				}
			}
			if dirErr != nil {
				failed = true
				continue
			}

			body, size, err := s.boundWaitingFile(ctx, scope, item.ID)
			if errors.Is(err, errInboxGone) {
				continue
			}
			if err != nil {
				if validate() != nil {
					return count, false
				}
				failed = true
				continue
			}
			if size != item.Size {
				body.Close()
				failed = true
				continue
			}
			err = stageInbox(dst, dir, item, body, record, validate, inboxHooks{})
			body.Close()
			if err != nil {
				if validate() != nil {
					return count, false
				}
				fmt.Fprintln(os.Stderr, "Taildrop publication:", err)
				failed = true
				continue
			}
			count++
		}
		// DELETE is generation-bound, not name-bound; 404 is a definitive
		// disappearance of this exact source and never deletes its replacement.
		if validate() != nil {
			return count, false
		}
		ackCtx, stop := context.WithTimeout(ctx, 10*time.Second)
		err = s.deleteBoundWaitingFile(ackCtx, scope, item.ID)
		stop()
		if err != nil {
			if validate() != nil {
				return count, false
			}
			fmt.Fprintln(os.Stderr, "Taildrop acknowledgement:", err)
			failed = true
			continue
		}
		if err := clearReceipt(record); err != nil {
			fmt.Fprintln(os.Stderr, "Taildrop receipt retirement:", err)
			failed = true
		}
	}
	return count, failed
}

func (s *service) notifyDelivery(count int, failed bool) {
	warn := failed && !s.delivery.warned
	s.delivery.warned = failed
	if count > 0 || warn {
		action := "com.aisyle.tailnova.RECEIVED"
		if failed {
			action = "com.aisyle.tailnova.RECEIVE_REVIEW"
		}
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		exec.CommandContext(ctx, "/system/bin/am", "start", "-f", "0x10000000", "-n", "com.aisyle.tailnova/.ReceiveNotifier", "-a", action).Run()
	}
}

var errInboxGone = errors.New("inbox item no longer present")

func (s *service) boundWaitingPage(ctx context.Context, scope inboxScope, after string) (inboxPage, error) {
	req, err := boundInboxRequest(ctx, scope.account, scope.session, http.MethodGet, "")
	if err != nil {
		return inboxPage{}, err
	}
	query := req.URL.Query()
	query.Set("limit", strconv.Itoa(inboxPageLimit))
	if after != "" {
		query.Set("after", after)
	}
	req.URL.RawQuery = query.Encode()
	res, err := s.client.DoLocalRequest(req)
	if err != nil {
		return inboxPage{}, err
	}
	defer res.Body.Close()
	if res.StatusCode != http.StatusOK {
		return inboxPage{}, fmt.Errorf("inbox list: HTTP %d", res.StatusCode)
	}
	return decodeWaitingPage(res.Body, after)
}

func (s *service) boundWaitingFile(ctx context.Context, scope inboxScope, id string) (io.ReadCloser, int64, error) {
	req, err := boundInboxRequest(ctx, scope.account, scope.session, http.MethodGet, id)
	if err != nil {
		return nil, 0, err
	}
	res, err := s.client.DoLocalRequest(req)
	if err != nil {
		return nil, 0, err
	}
	if res.StatusCode != http.StatusOK || res.ContentLength < 0 {
		res.Body.Close()
		if res.StatusCode == http.StatusNotFound {
			return nil, 0, errInboxGone
		}
		return nil, 0, fmt.Errorf("inbox item: HTTP %d, content length %d", res.StatusCode, res.ContentLength)
	}
	return res.Body, res.ContentLength, nil
}
func (s *service) deleteBoundWaitingFile(ctx context.Context, scope inboxScope, id string) error {
	req, err := boundInboxRequest(ctx, scope.account, scope.session, http.MethodDelete, id)
	if err != nil {
		return err
	}
	res, err := s.client.DoLocalRequest(req)
	if err != nil {
		return err
	}
	defer res.Body.Close()
	if res.StatusCode != http.StatusNoContent && res.StatusCode != http.StatusNotFound {
		return fmt.Errorf("inbox acknowledgement: HTTP %d", res.StatusCode)
	}
	return nil
}
