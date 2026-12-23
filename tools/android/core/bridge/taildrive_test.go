// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"fmt"
	"io"
	"net/http"
	"strings"
	"testing"
)

type driveRoundTrip func(*http.Request) (*http.Response, error)

func (f driveRoundTrip) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }
func TestDriveReadOnlyAndListing(t *testing.T) {
	xml := "<D:multistatus xmlns:D='DAV:'>"
	for _, x := range []struct{ p, prop string }{{"/my%20net/pc", ""}, {"/my%20net/pc/Docs/", "<D:collection/>"}, {"/my%20net/pc/a%20b%23.txt", ""}, {"/my%20net/pc/a%2Fb", ""}, {"/my%20net/pc/sub/n", ""}, {"http://elsewhere/hi", ""}, {"/my%20net/pc/%2e%2e", ""}, {"/my%20net/pc/Docs/", "<D:collection/>"}} {
		xml += fmt.Sprintf("<D:response><D:href>%s</D:href><D:propstat><D:prop><D:resourcetype>%s</D:resourcetype></D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>", x.p, x.prop)
	}
	c := &http.Client{Transport: driveRoundTrip(func(r *http.Request) (*http.Response, error) {
		if r.Method != "PROPFIND" || r.URL.Host != driveAddress || r.URL.EscapedPath() != "/my%20net/pc/" || r.Header.Get("Depth") != "1" {
			t.Fatal(r)
		}
		return &http.Response{StatusCode: 207, Header: http.Header{}, Body: io.NopCloser(strings.NewReader(xml + "</D:multistatus>"))}, nil
	})}
	items, e := driveList(context.Background(), c, "/my net/pc")
	if e != nil || len(items) != 2 || !items[0].Folder || items[0].Name != "Docs" || items[1].Name != "a b#.txt" {
		t.Fatal(items, e)
	}
	for _, p := range []string{"http://other", "/..", "/a//b", "/a/../b", "/a\\b", "/a\nb", "/a/"} {
		if goodDrivePath(p) {
			t.Fatal(p)
		}
	}
	if _, e := driveRequest(context.Background(), c, "DELETE", "/a"); e == nil {
		t.Fatal("write permitted")
	}
}
func TestDriveStatus(t *testing.T) {
	for code, msg := range map[int]string{403: "drive-denied", 404: "drive-not-found", 503: "drive-offline", 302: "drive-http-302"} {
		c := &http.Client{Transport: driveRoundTrip(func(r *http.Request) (*http.Response, error) {
			return &http.Response{StatusCode: code, Body: io.NopCloser(strings.NewReader("")), Header: http.Header{}}, nil
		})}
		_, e := driveRequest(context.Background(), c, "GET", "/t/m/s/name")
		if e == nil || e.Error() != msg {
			t.Fatal(code, e)
		}
	}
}
