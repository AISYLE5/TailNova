// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"context"
	"fmt"
	"os/exec"
	"strconv"
	"strings"
	"time"
)

const tag = "tn-bypass-v1"

func iptables(args ...string) (string, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 4*time.Second)
	defer cancel()
	out, err := exec.CommandContext(ctx, "/system/bin/iptables", append([]string{"-w", "2"}, args...)...).CombinedOutput()
	if err != nil {
		return "", fmt.Errorf("iptables %s: %w %s", args[0], err, strings.TrimSpace(string(out)))
	}
	return string(out), nil
}

func exception(r rule, dev string) string {
	// Narrow the return path even if a user supplied a wider prefix.
	src := r.Dst
	if src.Bits() < cgnat.Bits() {
		src = cgnat
	}
	proto := "tcp"
	if r.Proto == 17 {
		proto = "udp"
	}
	// RETURN skips the Tailscale anti-spoof drop but preserves Android INPUT rules.
	return strings.Join([]string{"-s", src.String(), "-i", dev, "-p", proto, "-m", proto, "--sport", strconv.Itoa(int(r.Port)),
		"-m", "conntrack", "--ctstate", "ESTABLISHED", "--ctdir", "REPLY", "-m", "comment", "--comment", tag, "-j", "RETURN"}, " ")
}

func exceptions(want map[rule]string) error {
	needed := map[string]bool{}
	for r, dev := range want {
		if r.Dst.Overlaps(cgnat) {
			needed[exception(r, dev)] = true
		}
	}
	list, err := iptables("-S", "ts-input")
	if err != nil {
		// tailscaled removes this chain on shutdown.
		if len(needed) == 0 && strings.Contains(err.Error(), "No chain") {
			return nil
		}
		return err
	}
	for _, line := range strings.Split(list, "\n") {
		spec, ok := strings.CutPrefix(line, "-A ts-input ")
		if !ok {
			continue
		}
		spec = strings.ReplaceAll(spec, "\""+tag+"\"", tag)
		if !strings.HasSuffix(spec, " --comment "+tag+" -j RETURN") {
			continue
		}
		if needed[spec] {
			delete(needed, spec)
			continue
		}
		if _, err = iptables(append([]string{"-D", "ts-input"}, strings.Fields(spec)...)...); err != nil {
			return err
		}
	}
	for spec := range needed {
		if _, err = iptables(append([]string{"-I", "ts-input", "1"}, strings.Fields(spec)...)...); err != nil {
			return err
		}
	}
	return nil
}
