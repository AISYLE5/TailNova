package drivebrowse

import (
	"bufio"
	"bytes"
	"io"
	"net/http"
	"strings"
	"testing"
)

type transport func(*http.Request) (*http.Response, error)

func (f transport) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }
func TestReadOnlyListing(t *testing.T) {
	xml := "<D:multistatus xmlns:D=\"DAV:\">"
	for _, v := range []struct{ h, typ, status string }{{"/net/pc/", "<D:collection/>", "200"}, {"/net/pc/docs/", "<D:collection/>", "200"}, {"/net/pc/docs/", "<D:collection/>", "200"}, {"/net/pc/readme.txt", "", "200"}, {"/net/pc/not-mine", "<D:collection/>", "403"}, {"/net/pc/hidden%2fpart", "<D:collection/>", "200"}, {"http://outside.invalid/net/pc/other", "<D:collection/>", "200"}, {"/net/pc/../../other", "<D:collection/>", "200"}, {"/net/pc/NUL", "<D:collection/>", "200"}} {
		xml += "<D:response><D:href>" + v.h + "</D:href><D:propstat><D:status>HTTP/1.1 " + v.status + " OK</D:status><D:prop><D:resourcetype>" + v.typ + "</D:resourcetype></D:prop></D:propstat></D:response>"
	}
	xml += "</D:multistatus>"
	c := &http.Client{Transport: transport(func(r *http.Request) (*http.Response, error) {
		if r.Method != "PROPFIND" || r.URL.Host != addr || r.URL.Path != "/net/pc/" || r.Header.Get("Depth") != "1" || r.Header.Get("Authorization") != "" {
			t.Fatal("unscoped request")
		}
		return &http.Response{StatusCode: 207, Body: io.NopCloser(strings.NewReader(xml)), Header: make(http.Header)}, nil
	})}
	a, e := list(c, "/net/pc")
	if e != nil || len(a) != 1 || a[0] != "docs" {
		t.Fatalf("list: %v %v", a, e)
	}
	for _, p := range []string{"/net/../private", "http://other.example", "//host", "/bad%2fpath", "/CON", "/net/pc/docs"} {
		if _, e := list(c, p); e == nil {
			t.Fatal(p)
		}
	}
}
func TestWizard(t *testing.T) {
	get := func(p string) ([]string, error) {
		return map[string][]string{"/": {"net"}, "/net": {"pc"}, "/net/pc": {"movie films"}}[p], nil
	}
	var b bytes.Buffer
	if wizard(false, get, strings.NewReader("0\nback\n0\n0\n0\n"), &b) != nil || !strings.HasSuffix(b.String(), "open 0\n/net/pc/movie films\n") {
		t.Fatal(b.String())
	}
	b.Reset()
	wizard(false, func(string) ([]string, error) { return nil, nil }, strings.NewReader(""), &b)
	if !strings.HasPrefix(b.String(), "empty 0\n") || strings.Contains(b.String(), "Setup") {
		t.Fatal("empty must not claim missing capabilities")
	}
	b.Reset()
	wizard(false, get, bufio.NewReader(strings.NewReader("99\n")), &b)
	if strings.Contains(b.String(), "open 0") {
		t.Fatal("unknown selection")
	}
}
