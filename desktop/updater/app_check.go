// SPDX-License-Identifier: BSD-3-Clause
// Read-only desktop application release check. Never feeds an application
// installer to the independent core updater or executes a downloaded file.
package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"fmt"
	"runtime"
)

const appFeedURL = "https://raw.githubusercontent.com/" + repo + "/main/feeds/desktop-app-update.json"

type appFeed struct {
	Schema                int
	Repo, Status, Version string
	Platforms             []string
}

func appCheckResult(raw []byte, installed, platform string, zh bool) (msg, page string, err error) {
	current := Version{Version: installed}
	if !current.valid() {
		return "", "", errors.New("invalid installed application version")
	}
	var f appFeed
	if err = json.Unmarshal(raw, &f); err != nil {
		return
	}
	if f.Schema != 1 || f.Repo != repo {
		return "", "", errors.New("invalid application channel")
	}
	if f.Status == "unpublished" {
		return word(zh, "TailNova 尚无正式桌面版本。当前版本：", "No public TailNova desktop release yet. Installed: ") + installed, "", nil
	}
	next := Version{Version: f.Version}
	if f.Status != "published" || !next.valid() || len(f.Platforms) == 0 {
		return "", "", errors.New("invalid application release")
	}
	supported := false
	for _, p := range f.Platforms {
		if p == platform {
			supported = true
		}
	}
	if !supported {
		return word(zh, "此平台尚无正式安装包。当前版本：", "No release installer for this platform yet. Installed: ") + installed, "", nil
	}
	if !next.after(current) {
		return word(zh, "没有更新的 TailNova 应用版本。当前版本：", "No newer TailNova application release. Installed: ") + installed, "", nil
	}
	page = "https://github.com/" + repo + "/releases/tag/v" + f.Version
	return fmt.Sprintf(word(zh, "TailNova %s → %s\n\n打开正式发布页查看安装包？", "TailNova %s → %s\n\nOpen the release page to view installers?"), installed, f.Version), page, nil
}

func checkApp(installed, flag string) error {
	zh := flag == "--ui-zh"
	if !zh && flag != "--ui-en" {
		return errors.New("unsupported application check language")
	}
	var raw bytes.Buffer
	_, e := fetch(appFeedURL, &raw, 64<<10)
	if e == nil {
		msg, page, err := appCheckResult(raw.Bytes(), installed, runtime.GOOS+"-"+runtime.GOARCH, zh)
		e = err
		if e == nil {
			if page == "" {
				notice(zh, msg)
				return nil
			}
			if !question(zh, msg) {
				return nil
			}
			e = openAppRelease(page)
			if e != nil {
				notice(zh, word(zh, "无法打开发布页：", "Could not open the release page: ")+page)
			}
			return e
		}
	}
	notice(zh, word(zh, "无法检查 TailNova 应用更新。请检查网络或确认应用更新通道已发布。\n", "Could not check TailNova application updates. Check your connection and whether the app channel is published.\n")+e.Error())
	return e
}
