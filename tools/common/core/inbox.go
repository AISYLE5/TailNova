// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"context"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"

	"tailscale.com/client/tailscale/apitype"
	"tailscale.com/ipn/ipnlocal"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/ipn/localapi"
	"tailscale.com/tailcfg"
	"tailscale.com/tnstate"
)

var (
	tailnovaIncoming            sync.Map
	tailnovaOutgoingSlots       = make(chan struct{}, 64)
	errTailNovaItemChanged      = errors.New("TailNova inbox item changed")
	errTailNovaInboxUnavailable = errors.New("TailNova inbox contains unidentified items")
	tailnovaInboxGeneration     uint64
	tailnovaInboxMu             sync.Mutex // serializes publication and compare-delete, even across manager turnover
)

type tailnovaItem struct {
	Name string
	Size int64
	ID   string
}

func tailnovaProfileRoot(root, profile, account string) string {
	h := sha256.Sum256([]byte(profile + "\x00" + account))
	return filepath.Join(root, "files", "tn4-"+hex.EncodeToString(h[:]))
}
func validItemID(id string) bool {
	if len(id) != 64 {
		return false
	}
	for _, c := range id {
		if !(c >= 'a' && c <= 'f' || c >= '0' && c <= '9') {
			return false
		}
	}
	return true
}

// Portable base names are shared by the private core admission, manifest,
// Android and desktop. The upstream validator supplies Unicode graphic and
// whitespace checks; the additional aliases are forbidden on every platform.
func tailnovaName(name string) bool {
	if validateBaseName(name) != nil || strings.HasSuffix(name, ".") || strings.Contains(name, "?") {
		return false
	}
	lower := strings.ToLower(name)
	if isPartialOrDeleted(lower) {
		return false
	}
	stem, _, _ := strings.Cut(lower, ".")
	stem = strings.TrimRight(stem, " ")
	switch stem {
	case "con", "prn", "aux", "nul", "conin$", "conout$":
		return false
	}
	if strings.HasPrefix(stem, "com") || strings.HasPrefix(stem, "lpt") {
		suf := stem[3:]
		if len(suf) == 1 && suf[0] >= '0' && suf[0] <= '9' || suf == "¹" || suf == "²" || suf == "³" {
			return false
		}
	}
	return true
}

func tailnovaConflictName(name string, n int) string {
	ext := filepath.Ext(name)
	for _, suffix := range []string{".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst"} {
		if strings.HasSuffix(name, suffix) {
			ext = suffix
			break
		}
	}
	if ext == name {
		ext = ""
	}
	suffix := fmt.Sprintf(" (%d)", n)
	stem := strings.TrimSuffix(name, ext)
	if len(ext)+len(suffix)+4 > 255 {
		stem, ext = name, ""
	}
	limit := 255 - len(ext) - len(suffix)
	if len(stem) > limit {
		stem = stem[:limit]
		for !utf8.ValidString(stem) {
			stem = stem[:len(stem)-1]
		}
	}
	return stem + suffix + ext
}

// A fixed-size private partial filename leaves room for the sender's stable
// identity and permits full 255-byte original names. Explicit peer resume
// requests use this same mapping, not an ambiguous truncated name.
func (m *manager) tailnovaPartialName(id clientID, name string) string {
	if m.opts.TailNovaScope == "" {
		return name + id.partialSuffix()
	}
	sum := sha256.Sum256([]byte(name))
	return ".tnp-" + hex.EncodeToString(sum[:]) + id.partialSuffix()
}

func (m *manager) tailnovaRoot() (*os.Root, string, error) {
	f, ok := m.opts.fileOps.(*fsFileOps)
	if !ok {
		return nil, "", errors.New("private inbox requires local storage")
	}
	root, err := f.root()
	return root, f.rootDir, err
}

// File identities are computed from the same handle that is streamed.
func (m *manager) tailnovaOpen(root *os.Root, name string) (tailnovaItem, *os.File, error) {
	if !tailnovaName(name) {
		return tailnovaItem{}, nil, ErrInvalidFileName
	}
	before, err := root.Lstat(name)
	if err != nil {
		return tailnovaItem{}, nil, err
	}
	if !before.Mode().IsRegular() {
		return tailnovaItem{}, nil, errTailNovaItemChanged
	}
	f, err := root.Open(name)
	if err != nil {
		return tailnovaItem{}, nil, err
	}
	st, err := f.Stat()
	if err != nil || !st.Mode().IsRegular() || !os.SameFile(before, st) {
		f.Close()
		if err == nil {
			err = errTailNovaItemChanged
		}
		return tailnovaItem{}, nil, err
	}
	fingerprint, err := tailnovaFileIdentity(f, st)
	if err != nil {
		f.Close()
		return tailnovaItem{}, nil, err
	}
	sum := sha256.Sum256([]byte(m.opts.TailNovaScope + "\x00" + name + "\x00" + fingerprint))
	return tailnovaItem{name, st.Size(), hex.EncodeToString(sum[:])}, f, nil
}

// The private spool is owned by this manager. Only the initial scan opens
// each file; publication/deletion increment the same sorted ID index.
func (m *manager) tailnovaIndexLocked(root *os.Root) error {
	if m.tailnovaItems != nil && m.tailnovaGeneration == tailnovaInboxGeneration {
		return nil
	}
	dir, err := root.Open(".")
	if err != nil {
		return err
	}
	defer dir.Close()
	entries, err := dir.ReadDir(-1)
	if err != nil {
		return err
	}
	items := make(map[string]tailnovaItem)
	faults := make(map[string]bool)
	for _, entry := range entries {
		name := entry.Name()
		if !entry.Type().IsRegular() || !tailnovaName(name) {
			continue
		}
		item, rc, err := m.tailnovaOpen(root, name)
		if err != nil {
			if !os.IsNotExist(err) {
				faults[name] = true
			}
			continue
		}
		rc.Close()
		items[item.ID] = item
	}
	m.tailnovaItems, m.tailnovaFaults = items, faults
	m.tailnovaGeneration = tailnovaInboxGeneration
	m.tailnovaSorted = nil
	m.tailnovaRevision++
	return nil
}
func (m *manager) tailnovaRefreshFaultsLocked(root *os.Root) {
	changed := false
	for name := range m.tailnovaFaults {
		item, rc, err := m.tailnovaOpen(root, name)
		if err != nil && !os.IsNotExist(err) {
			continue
		}
		if rc != nil {
			rc.Close()
			m.tailnovaItems[item.ID] = item
		}
		delete(m.tailnovaFaults, name)
		changed = true
	}
	if changed {
		m.tailnovaChangedLocked()
	}
}

func (m *manager) tailnovaChangedLocked() {
	tailnovaInboxGeneration++
	m.tailnovaGeneration = tailnovaInboxGeneration
	m.tailnovaRevision++
	m.tailnovaSorted = nil
}

type tailnovaInboxPage struct {
	Revision   uint64
	Items      []tailnovaItem
	Next       string
	Incomplete bool
}

func (p tailnovaInboxPage) writeJSON(w io.Writer) error {
	// This is a JSON response. Expanding each '&' in a valid filename to
	// six bytes can push a full page over the Android reader's 1 MiB limit.
	enc := json.NewEncoder(w)
	enc.SetEscapeHTML(false)
	return enc.Encode(p)
}

func (m *manager) tailnovaPage(after string, revision uint64, limit int) (tailnovaInboxPage, error) {
	tailnovaInboxMu.Lock()
	defer tailnovaInboxMu.Unlock()
	if m.tailnovaItems == nil || m.tailnovaGeneration != tailnovaInboxGeneration || after == "" && revision == 0 && len(m.tailnovaFaults) > 0 {
		fresh := m.tailnovaItems != nil && m.tailnovaGeneration == tailnovaInboxGeneration
		root, _, err := m.tailnovaRoot()
		if err != nil {
			return tailnovaInboxPage{}, err
		}
		defer root.Close()
		if err = m.tailnovaIndexLocked(root); err != nil {
			return tailnovaInboxPage{}, err
		}
		if fresh {
			m.tailnovaRefreshFaultsLocked(root)
		}
	}
	if revision != 0 && revision != m.tailnovaRevision {
		return tailnovaInboxPage{}, errTailNovaInboxChanged
	}
	if m.tailnovaSorted == nil {
		m.tailnovaSorted = make([]string, 0, len(m.tailnovaItems))
		for id := range m.tailnovaItems {
			m.tailnovaSorted = append(m.tailnovaSorted, id)
		}
		sort.Strings(m.tailnovaSorted)
	}
	start := sort.Search(len(m.tailnovaSorted), func(i int) bool { return m.tailnovaSorted[i] > after })
	end := min(start+limit, len(m.tailnovaSorted))
	p := tailnovaInboxPage{Revision: m.tailnovaRevision, Items: make([]tailnovaItem, 0, end-start), Incomplete: len(m.tailnovaFaults) > 0}
	for _, id := range m.tailnovaSorted[start:end] {
		p.Items = append(p.Items, m.tailnovaItems[id])
	}
	if end < len(m.tailnovaSorted) {
		p.Next = m.tailnovaSorted[end-1]
	}
	return p, nil
}
func (m *manager) tailnovaFindLocked(root *os.Root, id string) (tailnovaItem, *os.File, error) {
	if err := m.tailnovaIndexLocked(root); err != nil {
		return tailnovaItem{}, nil, err
	}
	cached, ok := m.tailnovaItems[id]
	if !ok {
		if len(m.tailnovaFaults) > 0 {
			return tailnovaItem{}, nil, errTailNovaInboxUnavailable
		}
		return tailnovaItem{}, nil, errTailNovaItemChanged
	}
	item, rc, err := m.tailnovaOpen(root, cached.Name)
	if err != nil || item.ID != id {
		if rc != nil {
			rc.Close()
		}
		if err == nil || os.IsNotExist(err) || errors.Is(err, errTailNovaItemChanged) {
			delete(m.tailnovaItems, id)
			if err == nil {
				m.tailnovaItems[item.ID] = item
			}
			if errors.Is(err, errTailNovaItemChanged) {
				m.tailnovaFaults[cached.Name] = true
			}
			m.tailnovaChangedLocked()
			return tailnovaItem{}, nil, errTailNovaItemChanged
		}
		return tailnovaItem{}, nil, err
	}
	return item, rc, nil
}
func (m *manager) tailnovaGet(id string) (tailnovaItem, io.ReadCloser, error) {
	tailnovaInboxMu.Lock()
	defer tailnovaInboxMu.Unlock()
	root, _, err := m.tailnovaRoot()
	if err != nil {
		return tailnovaItem{}, nil, err
	}
	defer root.Close()
	return m.tailnovaFindLocked(root, id)
}

// A durable rename into an invisible, random partial tombstone acknowledges
// this exact generation; deletion of the tombstone itself is only cleanup.
func (m *manager) tailnovaAckLocked(ctx context.Context, root *os.Root, dir string, item tailnovaItem, rc *os.File) error {
	if err := rc.Close(); err != nil {
		return err
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	tomb := ".tnack-" + item.ID + ".partial"
	if err := tailnovaRename(root, dir, item.Name, tomb); err != nil {
		return err
	}
	if m.tailnovaGeneration == tailnovaInboxGeneration {
		delete(m.tailnovaItems, item.ID)
	} else {
		m.tailnovaItems = nil
	}
	m.tailnovaChangedLocked()
	if err := root.Remove(tomb); err != nil && !os.IsNotExist(err) {
		m.deleter.Insert(tomb)
	}
	return nil
}

// A write-through rename may have moved the source before returning an I/O
// error. Complete retirement of that tombstone before reporting absence.
func (m *manager) tailnovaFinishAckLocked(root *os.Root, dir, id string) error {
	tomb := ".tnack-" + id + ".partial"
	if _, err := root.Lstat(tomb); err == nil {
		next := tomb + "-" + rand.Text() + ".partial"
		if err = tailnovaRename(root, dir, tomb, next); err != nil {
			return err
		}
		if err = root.Remove(next); err != nil && !os.IsNotExist(err) {
			m.deleter.Insert(next)
		}
	} else if !os.IsNotExist(err) {
		return err
	}
	return tailnovaSyncDirectory(root)
}
func (m *manager) tailnovaDelete(ctx context.Context, id string) error {
	tailnovaInboxMu.Lock()
	defer tailnovaInboxMu.Unlock()
	root, dir, err := m.tailnovaRoot()
	if err != nil {
		return err
	}
	defer root.Close()
	item, rc, err := m.tailnovaFindLocked(root, id)
	if err != nil {
		// A previous rename could have succeeded before directory fsync failed.
		// Never retire a client receipt on an unpersisted absence.
		if errors.Is(err, errTailNovaItemChanged) || os.IsNotExist(err) {
			if syncErr := m.tailnovaFinishAckLocked(root, dir, id); syncErr != nil {
				return syncErr
			}
		}
		return err
	}
	return m.tailnovaAckLocked(ctx, root, dir, item, rc)
}
func (m *manager) tailnovaDeleteName(name string) error {
	tailnovaInboxMu.Lock()
	defer tailnovaInboxMu.Unlock()
	root, dir, err := m.tailnovaRoot()
	if err != nil {
		return err
	}
	defer root.Close()
	item, rc, err := m.tailnovaOpen(root, name)
	if os.IsNotExist(err) {
		return tailnovaSyncDirectory(root)
	}
	if err != nil {
		return err
	}
	return m.tailnovaAckLocked(context.Background(), root, dir, item, rc)
}

func (m *manager) tailnovaPublish(partialPath, name string) (string, error) {
	if m.opts.TailNovaScope == "" {
		return m.opts.fileOps.Rename(partialPath, name)
	}
	tailnovaInboxMu.Lock()
	uncertain := false
	defer func() {
		tailnovaInboxMu.Unlock()
		if uncertain {
			m.totalReceived.Add(1)
			m.opts.SendFileNotify()
		}
	}()
	root, dir, err := m.tailnovaRoot()
	if err != nil {
		return "", err
	}
	defer root.Close()
	original := name
	for i := 0; i < 1000; i++ {
		if i > 0 {
			name = tailnovaConflictName(original, i)
		}
		if !tailnovaName(name) {
			return "", ErrInvalidFileName
		}
		err = tailnovaRename(root, dir, filepath.Base(partialPath), name)
		if os.IsExist(err) {
			continue
		}
		if err != nil {
			_, targetErr := root.Lstat(name)
			_, partialErr := root.Lstat(filepath.Base(partialPath))
			uncertain = targetErr == nil && os.IsNotExist(partialErr)
			m.tailnovaItems = nil
			m.tailnovaChangedLocked()
			return "", err
		}
		if m.tailnovaItems != nil && m.tailnovaGeneration == tailnovaInboxGeneration {
			item, rc, e := m.tailnovaOpen(root, name)
			if e != nil {
				m.tailnovaFaults[name] = true
			} else {
				rc.Close()
				m.tailnovaItems[item.ID] = item
			}
		} else {
			m.tailnovaItems = nil
		}
		m.tailnovaChangedLocked()
		return filepath.Join(dir, name), nil
	}
	return "", ErrFileExists
}

func init() {
	// LocalAPI matches the list exactly and item paths by their slash-terminated prefix.
	localapi.Register("tailnova-inbox", serveTailNovaInbox)
	localapi.Register("tailnova-inbox/", serveTailNovaInbox)
}

func serveTailNovaInbox(h *localapi.Handler, w http.ResponseWriter, r *http.Request) {
	if !h.PermitWrite {
		http.Error(w, "file access denied", 403)
		return
	}
	if r.Method != http.MethodGet && r.Method != http.MethodDelete {
		http.Error(w, "want GET or DELETE", 405)
		return
	}
	lb := h.LocalBackend()
	account, session := r.Header.Get("X-TailNova-Account"), r.Header.Get("X-TailNova-Session")
	ext, ok := ipnlocal.GetExt[*Extension](lb)
	if !ok {
		http.Error(w, "TailNova inbox account changed", 409)
		return
	}
	ctx, stop, err := lb.TailNovaRequestContext(r.Context(), account, session, true)
	if err != nil {
		http.Error(w, "TailNova inbox account changed", 409)
		return
	}
	defer stop()
	r = r.WithContext(ctx)
	m := ext.tailnovaInbox(account)
	check := func() bool {
		return m != nil && ext.tailnovaInbox(account) == m && lb.TailNovaSessionMatches(account, session, true)
	}
	if !check() {
		http.Error(w, "TailNova inbox account changed", 409)
		return
	}
	id := strings.TrimPrefix(r.URL.Path, "/localapi/v0/tailnova-inbox")
	id = strings.TrimPrefix(id, "/")
	if id == "" {
		if r.Method != http.MethodGet {
			http.Error(w, "want GET", 405)
			return
		}
		wait, err := strconv.Atoi(r.URL.Query().Get("waitsec"))
		if r.URL.Query().Get("waitsec") == "" {
			wait, err = 0, nil
		}
		if err != nil || wait < 0 || wait > 3600 {
			http.Error(w, "invalid waitsec", 400)
			return
		}
		limit := 1024
		if raw := r.URL.Query().Get("limit"); raw != "" {
			limit, err = strconv.Atoi(raw)
			if err != nil {
				http.Error(w, "invalid inbox limit", 400)
				return
			}
		}
		after := r.URL.Query().Get("after")
		var revision uint64
		if raw := r.URL.Query().Get("revision"); raw != "" {
			revision, err = strconv.ParseUint(raw, 10, 64)
		}
		if err != nil {
			http.Error(w, "invalid inbox revision", 400)
			return
		}
		var waitRev uint64
		if raw := r.URL.Query().Get("waitrev"); raw != "" {
			waitRev, err = strconv.ParseUint(raw, 10, 64)
		}
		if err != nil || limit < 1 || limit > 1024 || (after != "" && (!validItemID(after) || wait != 0)) || waitRev != 0 && (wait == 0 || revision != 0) {
			http.Error(w, "invalid inbox cursor", 400)
			return
		}
		if wait != 0 {
			ctx, done := context.WithTimeout(r.Context(), time.Duration(wait)*time.Second)
			defer done()
			if err := ext.awaitTailNovaInbox(ctx, account, m, waitRev); err != nil && ctx.Err() == nil {
				http.Error(w, "inbox changed or unavailable", 409)
				return
			}
		}
		page, err := m.tailnovaPage(after, revision, limit)
		if !check() || errors.Is(err, errTailNovaInboxChanged) {
			http.Error(w, "TailNova inbox changed", 409)
			return
		}
		if err != nil {
			http.Error(w, "inbox unavailable", 503)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		page.writeJSON(w)
		return
	}
	if !validItemID(id) {
		http.Error(w, "invalid item id", 400)
		return
	}
	fail := func(err error) {
		if errors.Is(err, errTailNovaItemChanged) || os.IsNotExist(err) {
			http.Error(w, "item no longer present", 404)
		} else {
			http.Error(w, "inbox item unavailable", 503)
		}
	}
	if r.Method == http.MethodDelete {
		// Revalidate after entering the profile session gate; manager storage is
		// itself pinned to that profile even if a new profile becomes current.
		if !check() {
			http.Error(w, "TailNova inbox account changed", 409)
			return
		}
		if err := m.tailnovaDelete(ctx, id); err != nil {
			fail(err)
			return
		}
		w.WriteHeader(http.StatusNoContent)
		return
	}
	item, rc, err := m.tailnovaGet(id)
	if err != nil {
		fail(err)
		return
	}
	defer rc.Close()
	if !check() {
		http.Error(w, "TailNova inbox account changed", 409)
		return
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Content-Length", fmt.Sprint(item.Size))
	controller := http.NewResponseController(w)
	stopRead := context.AfterFunc(ctx, func() { rc.Close(); controller.SetWriteDeadline(time.Now()) })
	defer stopRead()
	io.CopyN(w, tailnovaContextReader{ctx, rc}, item.Size)
}

// File targets for bound application requests are looked up by stable ID,
// rather than building and sorting every possible upstream target.
func (e *Extension) tailnovaTarget(account, target string, id tailcfg.StableNodeID) (*apitype.FileTarget, error) {
	nb := e.nodeBackend()
	p, ok := nb.PeerByStableID(id)
	if !ok || tnstate.PeerKey(p.User(), p.StableID()) != target || target == account || e.taildropTargetStatus(p, nb) != ipnstate.TaildropTargetAvailable {
		return nil, errTailNovaItemChanged
	}
	u := nb.PeerAPIBase(p)
	if u == "" {
		return nil, errTailNovaItemChanged
	}
	return &apitype.FileTarget{Node: p.AsStruct(), PeerAPIURL: u}, nil
}

type tailnovaContextReader struct {
	ctx context.Context
	r   io.Reader
}

func (r tailnovaContextReader) Read(p []byte) (int, error) {
	if err := r.ctx.Err(); err != nil {
		return 0, err
	}
	n, err := r.r.Read(p)
	if e := r.ctx.Err(); e != nil {
		return 0, e
	}
	return n, err
}
