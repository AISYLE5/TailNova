// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"fmt"
	"net/http"
	"strings"
	"testing"
)

func TestBoundInboxRequest(t *testing.T) {
	session, id := strings.Repeat("a", 32), strings.Repeat("b", 64)
	for _, method := range []string{http.MethodGet, http.MethodDelete} {
		r, err := boundInboxRequest(context.Background(), "42:node", session, method, id)
		if err != nil || r.Header.Get("X-TailNova-Account") != "42:node" ||
			r.Header.Get("X-TailNova-Session") != session || r.URL.EscapedPath() != "/localapi/v0/tailnova-inbox/"+id {
			t.Fatal(r, err)
		}
	}
	for _, id := range []string{"../file", "old-name.txt", "", strings.Repeat("g", 64), strings.Repeat("0", 63)} {
		if _, err := boundInboxRequest(context.Background(), "42:node", session, http.MethodDelete, id); err == nil {
			t.Fatalf("accepted %q", id)
		}
	}
	if _, err := boundInboxRequest(context.Background(), "42:node", "", http.MethodGet, ""); err == nil {
		t.Fatal("accepted unbound list")
	}
	r, err := boundInboxRequest(context.Background(), "42:node", session, http.MethodGet, "")
	if err != nil || r.URL.Path != "/localapi/v0/tailnova-inbox" {
		t.Fatal(r, err)
	}
}
func TestCompleteWaitingDelivery(t *testing.T) {
	a, b := strings.Repeat("a", 64), strings.Repeat("b", 64)
	row := func(name string, size int64, id string) string {
		return fmt.Sprintf(`{"Name":%q,"Size":%d,"ID":%q}`, name, size, id)
	}
	f, err := decodeWaitingPage(strings.NewReader(`{"Revision":1,"Items":[`+row("same.txt", 0, a)+","+row("same.txt", 1, b)+`],"Next":"","Incomplete":false}`), "")
	if err != nil || len(f.Items) != 2 || f.Items[1].ID != b {
		t.Fatal(f, err)
	}
	for _, raw := range []string{"[" + row("a", 1, a), "[" + row("a", -1, a) + "]", `[{"Name":"a","Size":1}]`,
		"[" + row("a", 1, a) + "," + row("b", 2, a) + "]", "[" + row("a", 1, "name") + "]", "null{}"} {
		if _, err := decodeWaitingPage(strings.NewReader(`{"Revision":1,"Items":`+raw+`,"Next":"","Incomplete":false}`), ""); err == nil {
			t.Fatalf("accepted %s", raw)
		}
	}
	for _, n := range []string{"中文🌐.txt", "COM10.txt", "a name.txt"} {
		if !validWaitingName(n) {
			t.Fatal(n)
		}
	}
	for _, n := range []string{"../bad", "a:b", "a?b", "a.", "a ", "CON", "COM¹.txt", "LPT².txt", "x\x00", "x\x7f"} {
		if validWaitingName(n) {
			t.Fatal(n)
		}
	}
}
