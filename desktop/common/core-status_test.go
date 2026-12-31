// SPDX-License-Identifier: BSD-3-Clause
package localapi

import (
	"net/http"
	"net/http/httptest"
	"testing"
)

func TestTailNovaStatePeerQuery(t *testing.T) {
	h := &Handler{PermitRead: true}
	for _, raw := range []string{"", "key=1:foo&key=1:bar", "ip=100.64.0.2&key=1:foo", "key=0:foo", "key=01:foo", "key=1:foo%2Fbar", "ip=::1", "ip=invalid", "unknown=1", "key=%zz"} {
		w := httptest.NewRecorder()
		// Assign RawQuery directly so malformed escape handling is tested too.
		r := httptest.NewRequest("GET", "/localapi/v0/tailnova-peer", nil)
		r.URL.RawQuery = raw
		h.serveTailNovaPeer(w, r)
		if w.Code != http.StatusBadRequest {
			t.Fatalf("%q: got %d", raw, w.Code)
		}
	}
	w := httptest.NewRecorder()
	h.serveTailNovaPeer(w, httptest.NewRequest("POST", "/localapi/v0/tailnova-peer?key=1:test", nil))
	if w.Code != http.StatusMethodNotAllowed {
		t.Fatal(w.Code)
	}
	w = httptest.NewRecorder()
	h.PermitRead = false
	h.serveTailNovaPeer(w, httptest.NewRequest("GET", "/localapi/v0/tailnova-peer?key=1:test", nil))
	if w.Code != http.StatusForbidden {
		t.Fatal(w.Code)
	}
}
