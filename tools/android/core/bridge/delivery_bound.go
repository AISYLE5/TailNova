// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"strings"
	"unicode"
	"unicode/utf8"
)

type waitingDelivery struct {
	Name string
	Size int64
	ID   string
}

func validInboxID(id string) bool { return validHexID(id, 64) }

func validWaitingName(name string) bool {
	if name == "" || len(name) > 255 || !utf8.ValidString(name) || name == "." || name == ".." ||
		strings.ContainsAny(name, "/\\:*?\"<>|") ||
		strings.HasSuffix(name, ".") || strings.TrimSpace(name) != name || strings.HasSuffix(strings.ToLower(name), ".partial") || strings.HasSuffix(strings.ToLower(name), ".deleted") {
		return false
	}
	for _, c := range name {
		if !unicode.IsGraphic(c) {
			return false
		}
	}
	stem, _, _ := strings.Cut(name, ".")
	stem = strings.ToLower(strings.TrimRight(stem, " "))
	switch stem {
	case "con", "prn", "aux", "nul", "conin$", "conout$":
		return false
	}
	if strings.HasPrefix(stem, "com") || strings.HasPrefix(stem, "lpt") {
		suffix := stem[3:]
		if (len(suffix) == 1 && suffix[0] >= '0' && suffix[0] <= '9') ||
			suffix == "¹" || suffix == "²" || suffix == "³" {
			return false
		}
	}
	return true
}

// Account, live session, and immutable item ID are required for every local
// request. A name is only display data and can never authorize deletion.
func boundInboxRequest(ctx context.Context, account, session, method, id string) (*http.Request, error) {
	if !validExpectedAccount(account) || !validPolicySession(session) ||
		(method != http.MethodGet && method != http.MethodDelete) ||
		(id == "" && method != http.MethodGet) || (id != "" && !validInboxID(id)) {
		return nil, fmt.Errorf("invalid bound inbox request")
	}
	path := "/localapi/v0/tailnova-inbox"
	if id != "" {
		path += "/" + id
	}
	req, err := http.NewRequestWithContext(ctx, method, "http://local-tailscaled.sock"+path, nil)
	if err != nil {
		return nil, err
	}
	req.Header.Set("X-TailNova-Account", account)
	req.Header.Set("X-TailNova-Session", session)
	return req, nil
}

const inboxPageLimit = 1024

type inboxPage struct {
	Revision   uint64
	Items      []waitingDelivery
	Next       string
	Incomplete bool
}

func decodeWaitingPage(src io.Reader, after string) (inboxPage, error) {
	var page inboxPage
	limit := &io.LimitedReader{R: src, N: 1024*1024 + 1}
	// Pointers distinguish a missing field from a valid empty page/zero size.
	var raw struct {
		Revision *uint64
		Items    *[]struct {
			Name *string
			Size *int64
			ID   *string
		}
		Next       *string
		Incomplete *bool
	}
	d := json.NewDecoder(limit)
	if err := d.Decode(&raw); err != nil {
		return page, err
	}
	if raw.Revision == nil || raw.Items == nil || raw.Next == nil || raw.Incomplete == nil || len(*raw.Items) > inboxPageLimit || d.Decode(new(any)) != io.EOF || limit.N <= 0 {
		return page, fmt.Errorf("invalid inbox page")
	}
	page.Revision, page.Next, page.Incomplete = *raw.Revision, *raw.Next, *raw.Incomplete
	for _, row := range *raw.Items {
		if row.Name == nil || row.Size == nil || row.ID == nil || *row.Size < 0 || *row.Name == "" || len(*row.Name) > 255 || !validInboxID(*row.ID) || *row.ID <= after {
			return page, fmt.Errorf("invalid inbox item")
		}
		page.Items = append(page.Items, waitingDelivery{Name: *row.Name, Size: *row.Size, ID: *row.ID})
		after = *row.ID
	}
	if page.Next != "" && (len(page.Items) != inboxPageLimit || page.Next != after) {
		return page, fmt.Errorf("invalid inbox cursor")
	}
	return page, nil
}
