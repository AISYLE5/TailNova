// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"tailscale.com/util/cmpver"
	"tailscale.com/version"
)

type document = map[string]any

func field(path, key string) string {
	data, _ := read(path)
	for line := range strings.SplitSeq(data, "\n") {
		if value, ok := strings.CutPrefix(line, key+"="); ok {
			return strings.TrimSpace(value)
		}
	}
	return ""
}

func logTail(path string, n int) string {
	f, err := os.Open(path)
	if err != nil {
		return ""
	}
	defer f.Close()
	st, err := f.Stat()
	if err != nil {
		return ""
	}
	offset := max(int64(0), st.Size()-256*1024)
	buf := make([]byte, st.Size()-offset)
	size, _ := f.ReadAt(buf, offset)
	buf = buf[:size]
	for i := len(buf) - 2; i >= 0; i-- {
		if buf[i] == '\n' {
			n--
			if n == 0 {
				return string(buf[i+1:])
			}
		}
	}
	return string(buf)
}

// Same dispatcher for the live socket and commands while the daemon is stopped.
func (s *service) admin(w io.Writer, args []string) {
	enc := json.NewEncoder(w)
	fail := func(reason string) { enc.Encode(document{"ok": false, "error": reason}) }
	if len(args) < 3 {
		fail("invalid command")
		return
	}
	state, adb := args[0], args[1]
	args = args[2:]
	op := args[0]
	switch op {
	case "taildrive":
		reply, err := s.taildrive(args[1:])
		if err != nil {
			fail(err.Error())
		} else {
			enc.Encode(reply)
		}
		return
	case "logs":
		n := 120
		if len(args) == 2 {
			if i, e := strconv.Atoi(args[1]); e == nil && i > 0 && i <= 99999 {
				n = i
			}
		}
		enc.Encode(document{"ok": true, "log": logTail(home+"/run/tailscaled.log", n)})
		return
	case "receive-dir":
		restore := len(args) == 3 && args[2] == "restore-existing"
		if (!restore && len(args) != 2) || !strings.HasPrefix(args[1], "/storage/") || filepath.Clean(args[1]) != args[1] || strings.ContainsAny(args[1], "\r\n") {
			fail("invalid storage path")
			return
		}
		root, err := os.OpenRoot("/storage")
		if err != nil {
			fail("storage unavailable")
			return
		}
		defer root.Close()
		dir := strings.TrimPrefix(args[1], "/storage/")
		if restore {
			saved, err := read(home + "/taildrop.dir")
			if err != nil {
				fail("cannot read directory setting")
				return
			}
			if !canRestoreChoice(root, saved, args[1]) {
				enc.Encode(document{"ok": true, "restored": false})
				return
			}
		} else if root.MkdirAll(dir, 0755) != nil {
			fail("cannot create directory")
			return
		}
		dst, e := root.Stat(dir)
		if e != nil || !dst.IsDir() {
			fail("cannot create directory")
			return
		}
		if writeSetting(home+"/taildrop.dir", explicitReceivePath(args[1])) != nil {
			fail("cannot save directory")
			return
		}
		enc.Encode(document{"ok": true, "restored": restore})
		return
	case "bypass":
		switch len(args) {
		case 1:
			args[0] = "show"
		case 3:
			args[0] = "set"
		default:
			fail("invalid policy")
			return
		}
		result, err := run(home, "/data/misc/net/rt_tables", args)
		result.OK = err == nil
		if err != nil {
			result.Config = ""
			result.Error = err.Error()
		}
		enc.Encode(result)
		return
	case "update-check", "update", "rollback", "scheduled", "update-status":
		if s != nil && op != "update-check" {
			fail("requires maintenance process")
			return
		}
		result, err := maintenance(op, args[1:])
		if err != nil {
			fail(err.Error())
			return
		}
		enc.Encode(result)
		return
	case "set", "login", "logout":
		if s == nil {
			fail("core unavailable")
			return
		}
		if op == "set" {
			if len(args) != 3 {
				fail("invalid preference")
				return
			}
			op = args[1] + "=" + args[2]
		}
		ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
		defer cancel()
		if !s.account(ctx, w, op) {
			return
		}
	case "report":
		if s != nil {
			s.report(w, args)
			return
		}
	case "status":
	default:
		fail("unknown command")
		return
	}
	supervisor := "running"
	if state == "absent" {
		supervisor = "stopped"
	}
	meta := []string{supervisor, os.Getenv("TS_PORT"), adb, field(moduleDir+"/module.prop", "version")}
	if s != nil && s.dashboard(w, meta) {
		return
	}
	daemon, health, backend := "stopped", "stopped", "Stopped"
	if state == "running" {
		daemon, health, backend = "running", "localapi", "NoState"
	} else if wanted() {
		health = "starting"
	}
	latest, _ := read(home + "/run/latest.version")
	if cmpver.Compare(latest, version.Short()) <= 0 {
		latest = ""
	}
	enc.Encode(document{"ok": true, "bridge": false, "daemon": daemon, "health": health, "backend": backend, "module": meta[3], "udpPort": meta[1], "adbPort": adb, "supervisor": supervisor, "version": version.Short(), "latest": latest, "self": document{}, "tailnet": document{}, "peers": []string{}, "prefs": document{}, "exitNode": nil})
}

func (s *service) report(w io.Writer, args []string) {
	st := s.lb.Status()
	mode := "summary"
	if len(args) > 1 {
		mode = args[1]
	}
	fmt.Fprintln(w, "Backend", st.BackendState)
	if mode == "summary" || mode == "all" {
		if n := st.Self; n != nil {
			fmt.Fprintln(w, "Self", n.HostName, n.OS, n.TailscaleIPs, "Relay", n.Relay, "Endpoints", n.Addrs)
		}
		if t := st.CurrentTailnet; t != nil {
			fmt.Fprintln(w, "DNS", t.MagicDNSEnabled, t.MagicDNSSuffix)
		}
		if e := st.ExitNodeStatus; e != nil {
			fmt.Fprintln(w, "Exit", e.ID, e.Online, e.TailscaleIPs)
		}
	}
	online, exits := 0, 0
	for _, id := range st.Peers() {
		n := st.Peer[id]
		if n.Online {
			online++
		}
		if n.ExitNodeOption {
			exits++
		}
		if mode == "all" || mode == "peer" || mode == "exit-node" && n.ExitNodeOption || n.ExitNode {
			fmt.Fprintf(w, "%s\t%s\t%v\t%s\tonline=%t exit=%t rx=%d tx=%d\n", n.HostName, n.OS, n.TailscaleIPs, n.Relay, n.Online, n.ExitNodeOption, n.RxBytes, n.TxBytes)
		}
	}
	fmt.Fprintf(w, "Peers %d online / %d offline, %d exit nodes\n", online, len(st.Peer)-online, exits)
}
