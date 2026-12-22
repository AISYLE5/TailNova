package main

import (
	"strings"
	"testing"
)

func TestDesktopAppChannel(t *testing.T) {
	const pre = `{"schema":1,"repo":"AISYLE5/TailNova",`
	tests := []struct {
		data, installed, target, word, page string
		invalid                             bool
	}{
		{pre + `"status":"unpublished"}`, "1.0.0", "windows-arm64", "No public", "", false},
		{pre + `"status":"published","version":"1.10.0","platforms":["windows-arm64","linux-amd64"]}`, "1.9.0", "windows-arm64", "1.10.0", "https://github.com/AISYLE5/TailNova/releases/tag/v1.10.0", false},
		{pre + `"status":"published","version":"1.0.0","platforms":["linux-amd64"]}`, "1.0.0", "linux-amd64", "No newer", "", false},
		{pre + `"status":"published","version":"1.0.0","platforms":["linux-amd64"]}`, "2.0.0", "linux-amd64", "No newer", "", false},
		{pre + `"status":"published","version":"2.0.0","platforms":["linux-amd64"]}`, "1.0.0", "windows-arm64", "No release installer", "", false},
		{pre + `"status":"published","version":"1.2.3/other","platforms":["linux-amd64"]}`, "1.0.0", "linux-amd64", "", "", true},
		{`{"schema":1,"repo":"Other/TailNova","status":"unpublished"}`, "1.0.0", "linux-amd64", "", "", true},
	}
	for _, c := range tests {
		msg, url, e := appCheckResult([]byte(c.data), c.installed, c.target, false)
		if (e != nil) != c.invalid || url != c.page || !strings.Contains(msg, c.word) {
			t.Fatalf("%s => %s %s %v", c.data, msg, url, e)
		}
	}
}
