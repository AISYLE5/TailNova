// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"fmt"
	"path/filepath"
	"strings"
	"unicode/utf8"
)

func numbered(name string, n int) string {
	if n == 0 {
		return name
	}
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
	stem := strings.TrimSuffix(name, ext)
	tag := fmt.Sprintf(" (%d)", n)
	// Keep the extension intact unless it alone consumes the component budget.
	if len(ext)+len(tag)+utf8.UTFMax > 255 {
		stem, ext = name, ""
	}
	limit := 255 - len(tag) - len(ext)
	if len(stem) > limit {
		stem = stem[:limit]
		for len(stem) > 0 && !utf8.ValidString(stem) {
			stem = stem[:len(stem)-1]
		}
	}
	return stem + tag + ext
}
