// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"path"
	"sort"
	"strings"
	"unicode"
	"unicode/utf8"
)

const driveAddress = "100.100.100.100:8080"

type driveItem struct {
	Name   string `json:"name"`
	Folder bool   `json:"folder"`
	Size   int64  `json:"size"`
}

var errDrivePath = errors.New("drive-path")

func goodDrivePath(p string) bool {
	if p == "/" {
		return true
	}
	if len(p) > 4096 || !strings.HasPrefix(p, "/") || !utf8.ValidString(p) {
		return false
	}
	for _, n := range strings.Split(p[1:], "/") {
		if n == "" || n == "." || n == ".." || len(n) > 255 || strings.Contains(n, "\\") || strings.IndexFunc(n, unicode.IsControl) >= 0 {
			return false
		}
	}
	return true
}
func driveRequest(ctx context.Context, client *http.Client, method, p string) (*http.Response, error) {
	if !goodDrivePath(p) {
		return nil, errDrivePath
	}
	u := url.URL{Scheme: "http", Host: driveAddress, Path: p}
	var data io.Reader
	if method == "PROPFIND" {
		if !strings.HasSuffix(u.Path, "/") {
			u.Path += "/"
		}
		data = strings.NewReader(`<D:propfind xmlns:D="DAV:"><D:prop><D:resourcetype/><D:getcontentlength/></D:prop></D:propfind>`)
	} else if method != "GET" {
		return nil, errDrivePath
	}
	req, err := http.NewRequestWithContext(ctx, method, u.String(), data)
	if err != nil {
		return nil, err
	}
	if data != nil {
		req.Header.Set("Depth", "1")
		req.Header.Set("Content-Type", "application/xml; charset=utf-8")
	}
	r, err := client.Do(req)
	if err != nil {
		return nil, errors.New("drive-offline")
	}
	if (method == "PROPFIND" && r.StatusCode == 207) || (method == "GET" && r.StatusCode == 200) {
		return r, nil
	}
	r.Body.Close()
	switch r.StatusCode {
	case 401, 403:
		return nil, errors.New("drive-denied")
	case 404, 410:
		return nil, errors.New("drive-not-found")
	case 502, 503, 504:
		return nil, errors.New("drive-offline")
	}
	return nil, fmt.Errorf("drive-http-%d", r.StatusCode)
}
func driveList(ctx context.Context, cl *http.Client, p string) ([]driveItem, error) {
	r, e := driveRequest(ctx, cl, "PROPFIND", p)
	if e != nil {
		return nil, e
	}
	defer r.Body.Close()
	return parseDriveListing(r.Body, p)
}
func parseDriveListing(body io.Reader, dir string) ([]driveItem, error) {
	var d struct {
		XMLName xml.Name `xml:"DAV: multistatus"`
		Rows    []struct {
			Href  string `xml:"DAV: href"`
			Stats []struct {
				Status string `xml:"DAV: status"`
				Prop   struct {
					Collection *struct{} `xml:"DAV: resourcetype>collection"`
					Length     int64     `xml:"DAV: getcontentlength"`
				} `xml:"DAV: prop"`
			} `xml:"DAV: propstat"`
		} `xml:"DAV: response"`
	}
	b, e := io.ReadAll(io.LimitReader(body, (4<<20)+1))
	if e != nil || len(b) > 4<<20 {
		return nil, errors.New("drive-list-limit")
	}
	if e = xml.Unmarshal(b, &d); e != nil {
		return nil, errors.New("drive-response")
	}
	out := []driveItem{}
	seen := map[string]bool{}
	for _, row := range d.Rows {
		u, e := url.Parse(row.Href)
		if e != nil || u.User != nil || u.RawQuery != "" || u.Fragment != "" || (u.IsAbs() && (u.Scheme != "http" || u.Host != driveAddress)) || (!u.IsAbs() && u.Host != "") {
			continue
		}
		raw := strings.ToLower(u.EscapedPath())
		if strings.Contains(raw, "%2f") || strings.Contains(raw, "%5c") {
			continue
		}
		p := strings.TrimSuffix(u.Path, "/")
		if !strings.HasPrefix(p, "/") {
			p = strings.TrimSuffix(dir, "/") + "/" + p
		}
		if !goodDrivePath(p) || p == dir || path.Dir(p) != dir || seen[p] {
			continue
		}
		// A missing optional content length can have a separate 404 propstat.
		for _, st := range row.Stats {
			fields := strings.Fields(st.Status)
			if len(fields) < 2 || fields[1] != "200" {
				continue
			}
			out = append(out, driveItem{path.Base(p), st.Prop.Collection != nil, st.Prop.Length})
			seen[p] = true
			break
		}
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Folder != out[j].Folder {
			return out[i].Folder
		}
		return out[i].Name < out[j].Name
	})
	return out, nil
}
