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
	ports := strconv.Itoa(int(r.Port))
	if r.EndPort != r.Port {
		ports += ":" + strconv.Itoa(int(r.EndPort))
	}
	return strings.Join([]string{"-s", src.String(), "-i", dev, "-p", proto, "-m", proto, "--sport", ports,
		"-m", "conntrack", "--ctstate", "ESTABLISHED", "--ctdir", "REPLY", "-m", "comment", "--comment", tag, "-j", "RETURN"}, " ")
}

// reconcileExceptionList keeps only exact requested rules before other
// filters. A moved RETURN must be removed and reinserted at chain head.
func reconcileExceptionList(list string, desired map[string]bool) (stale []string, missing map[string]bool) {
	missing = make(map[string]bool, len(desired))
	for spec := range desired {
		missing[spec] = true
	}
	beforeOthers := true
	for _, line := range strings.Split(list, "\n") {
		spec, ok := strings.CutPrefix(line, "-A ts-input ")
		if !ok {
			continue
		}
		spec = strings.ReplaceAll(spec, "\""+tag+"\"", tag)
		if !strings.HasSuffix(spec, " --comment "+tag+" -j RETURN") {
			beforeOthers = false
			continue
		}
		if missing[spec] && beforeOthers {
			delete(missing, spec)
			continue
		}
		stale = append(stale, spec)
	}
	return stale, missing
}
func exceptions(want map[rule]string) error {
	desired := map[string]bool{}
	for r, dev := range want {
		if r.Dst.Overlaps(cgnat) {
			desired[exception(r, dev)] = true
		}
	}
	list, err := iptables("-S", "ts-input")
	if err != nil {
		// tailscaled removes this chain on shutdown.
		if len(desired) == 0 && strings.Contains(err.Error(), "No chain") {
			return nil
		}
		return err
	}
	stale, missing := reconcileExceptionList(list, desired)
	for _, spec := range stale {
		if _, err = iptables(append([]string{"-D", "ts-input"}, strings.Fields(spec)...)...); err != nil {
			return err
		}
	}
	for spec := range missing {
		if _, err = iptables(append([]string{"-I", "ts-input", "1"}, strings.Fields(spec)...)...); err != nil {
			return err
		}
	}
	if len(stale) != 0 || len(missing) != 0 {
		list, err = iptables("-S", "ts-input")
		if err != nil {
			return err
		}
		stale, missing = reconcileExceptionList(list, desired)
		if len(stale) != 0 || len(missing) != 0 {
			return fmt.Errorf("kernel did not confirm bypass firewall exceptions")
		}
	}
	return nil
}
