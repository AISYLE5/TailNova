// SPDX-License-Identifier: BSD-3-Clause
// Package drivebrowse lists folders from the local, official Taildrive endpoint.
// It never accepts a host, a credential or a policy; it issues only PROPFIND.
package drivebrowse

import (
	"bufio"
	"bytes"
	"context"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"path"
	"sort"
	"strconv"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

const addr = "100.100.100.100:8080"
const max = 2 << 20

func part(s string) bool {
	if !utf8.ValidString(s) || s == "" || s == "." || s == ".." || len(s) > 255 || strings.TrimSpace(s) != s || strings.HasSuffix(s, ".") || strings.ContainsAny(s, "/\\:*?\"<>|%") || strings.IndexFunc(s, func(r rune) bool {
		return unicode.IsControl(r) || unicode.Is(unicode.Cf, r) || r == 0x2028 || r == 0x2029
	}) >= 0 {
		return false
	}
	base := strings.ToUpper(strings.Split(s, ".")[0])
	if base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || len(base) == 4 && base[3] >= '1' && base[3] <= '9' && (strings.HasPrefix(base, "COM") || strings.HasPrefix(base, "LPT")) {
		return false
	}
	return true
}
func list(h *http.Client, dir string) ([]string, error) {
	if dir != "/" {
		ss := strings.Split(strings.TrimPrefix(dir, "/"), "/")
		if !strings.HasPrefix(dir, "/") || len(ss) > 2 {
			return nil, errors.New("invalid")
		}
		for _, s := range ss {
			if !part(s) {
				return nil, errors.New("invalid")
			}
		}
	}
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	u := url.URL{Scheme: "http", Host: addr, Path: strings.TrimSuffix(dir, "/") + "/"}
	req, e := http.NewRequestWithContext(ctx, "PROPFIND", u.String(), strings.NewReader("<D:propfind xmlns:D=\"DAV:\"><D:prop><D:resourcetype/></D:prop></D:propfind>"))
	if e != nil {
		return nil, e
	}
	req.Header.Set("Depth", "1")
	req.Header.Set("Content-Type", "application/xml; charset=utf-8")
	r, e := h.Do(req)
	if e != nil {
		return nil, errors.New("offline")
	}
	defer r.Body.Close()
	if r.StatusCode != 207 {
		if r.StatusCode == 401 || r.StatusCode == 403 {
			return nil, errors.New("denied")
		}
		return nil, errors.New("offline")
	}
	b, e := io.ReadAll(io.LimitReader(r.Body, max+1))
	if e != nil || len(b) > max {
		return nil, errors.New("large")
	}
	var multi struct {
		XMLName  xml.Name `xml:"DAV: multistatus"`
		Response []struct {
			Href  string `xml:"href"`
			Stats []struct {
				Status     string    `xml:"status"`
				Collection *struct{} `xml:"prop>resourcetype>collection"`
			} `xml:"propstat"`
		} `xml:"response"`
	}
	if xml.Unmarshal(b, &multi) != nil {
		return nil, errors.New("invalid")
	}
	var names []string
	seen := map[string]bool{}
	for _, row := range multi.Response {
		v, e := url.Parse(row.Href)
		if e != nil || v.User != nil || v.RawQuery != "" || v.Fragment != "" || v.Opaque != "" || v.IsAbs() && (v.Scheme != "http" || v.Host != addr) || !v.IsAbs() && v.Host != "" {
			continue
		}
		raw := strings.ToLower(v.EscapedPath())
		if strings.Contains(raw, "%2f") || strings.Contains(raw, "%5c") {
			continue
		}
		p := strings.TrimSuffix(v.Path, "/")
		if !strings.HasPrefix(p, "/") {
			p = strings.TrimSuffix(dir, "/") + "/" + p
		}
		name := path.Base(p)
		if p != strings.TrimSuffix(dir, "/")+"/"+name || !part(name) || seen[name] {
			continue
		}
		for _, st := range row.Stats {
			f := strings.Fields(st.Status)
			if len(f) > 1 && f[1] == "200" && st.Collection != nil {
				seen[name] = true
				names = append(names, name)
				break
			}
		}
	}
	if len(names) > 512 {
		return nil, errors.New("large")
	}
	sort.Strings(names)
	return names, nil
}

type lister func(string) ([]string, error)

func wizard(zh bool, get lister, r io.Reader, w io.Writer) error {
	tr := func(a, b string) string {
		if zh {
			return a
		}
		return b
	}
	sc := bufio.NewScanner(r)
	sc.Buffer(make([]byte, 128), 512)
	var levels []string
	report := func(k, s string, opts []string) error {
		var b bytes.Buffer
		fmt.Fprintf(&b, "%s %d\n%s\n", k, len(opts), s)
		for _, v := range opts {
			fmt.Fprintln(&b, v)
		}
		_, e := w.Write(b.Bytes())
		return e
	}
	for {
		dir := "/" + strings.Join(levels, "/")
		opts, e := get(dir)
		if e != nil {
			s := tr("暂时无法读取。请检查网络连接并重试。", "Cannot load folders. Check your connection and retry.")
			switch e.Error() {
			case "denied":
				s = tr("你不能访问这个位置。请联系共享者确认权限。", "You cannot access this location. Ask the person sharing it.")
			case "large":
				s = tr("列表太大，请使用系统文件管理器浏览。", "This list is too large. Open it in your file manager.")
			}
			return report("error", s, nil)
		}
		label := []string{tr("选择网络", "Choose a network"), tr("选择共享电脑", "Choose a computer"), tr("选择要打开的共享文件夹", "Choose a shared folder")}[len(levels)]
		if len(opts) == 0 {
			label = tr("这里还没有可见的共享。请确认对方已共享文件夹并允许你访问。", "No shares are visible here. Check with the person sharing the folder.")
			if len(levels) == 0 {
				return report("empty", label, nil)
			}
		}
		if len(levels) > 0 {
			label += " · " + levels[len(levels)-1]
		}
		if e := report("list", label, opts); e != nil {
			return e
		}
		if !sc.Scan() {
			return nil
		}
		answer := sc.Text()
		if answer == "back" {
			if len(levels) > 0 {
				levels = levels[:len(levels)-1]
			}
			continue
		}
		i, e := strconv.Atoi(answer)
		if e != nil || i < 0 || i >= len(opts) {
			return nil
		}
		levels = append(levels, opts[i])
		if len(levels) == 3 {
			return report("open", "/"+strings.Join(levels, "/"), nil)
		}
	}
}
func Main(args []string) int {
	if len(args) != 1 {
		return 2
	}
	t := &http.Transport{Proxy: nil, DisableCompression: true, DisableKeepAlives: true, MaxResponseHeaderBytes: 32 << 10}
	defer t.CloseIdleConnections()
	h := &http.Client{Transport: t, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	if wizard(args[0] == "zh", func(p string) ([]string, error) { return list(h, p) }, os.Stdin, os.Stdout) != nil {
		return 1
	}
	return 0
}
