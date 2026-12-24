// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"net"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
)

func TestPolicyCacheRequiresMatchingOwnedState(t *testing.T) {
	r := rule{selector{netip.MustParsePrefix("100.64.0.0/10"), 6, 443}, 2024}
	want := map[rule]string{r: "wlan0"}
	have := map[rule]bool{r: true}
	cache := policyCache{valid: true, want: map[rule]string{r: "wlan0"}}
	if !cache.unchanged(want, have) {
		t.Fatal("identical policy did not reuse firewall result")
	}
	if cache.unchanged(want, nil) {
		t.Fatal("missing kernel rule was ignored")
	}
	if cache.unchanged(map[rule]string{r: "rmnet0"}, have) {
		t.Fatal("interface changed but was ignored")
	}
	if cache.unchanged(nil, have) {
		t.Fatal("stale kernel rule was ignored")
	}
	cache.valid = false
	if cache.unchanged(want, have) {
		t.Fatal("guard verification was skipped")
	}
}

// Run the cross-compiled test with TN_NETNS=1 under busybox unshare -n.
// All device and rule mutations are confined to a fresh network namespace.
func TestPolicy(t *testing.T) {
	if os.Getenv("TN_NETNS") != "1" {
		t.Skip("requires isolated Android network namespace")
	}
	initNS, err := os.Readlink("/proc/1/ns/net")
	if err != nil {
		t.Fatalf("read PID 1 network namespace: %v", err)
	}
	selfNS, err := os.Readlink("/proc/self/ns/net")
	if err != nil {
		t.Fatalf("read own network namespace: %v", err)
	}
	if initNS == selfNS {
		t.Fatal("not isolated from PID 1 network namespace")
	}
	sh := func(line string) string {
		fields := strings.Fields(line)
		out, err := exec.Command(fields[0], fields[1:]...).CombinedOutput()
		if err != nil {
			t.Fatalf("%s: %s (%v)", line, out, err)
		}
		return string(out)
	}
	dir := os.Getenv("TN_TEST_DIR")
	if dir == "" {
		t.Fatal("set TN_TEST_DIR to a private scratch directory")
	}
	names := filepath.Join(dir, "rt_tables")
	if err := os.WriteFile(names, []byte("2024 wlan0\n2025 tun0\n"), 0600); err != nil {
		t.Fatal(err)
	}
	for _, line := range []string{
		"ip link set lo up",
		"ip link add tailscale0 type dummy",
		"ip link set tailscale0 up",
		"ip addr add 100.88.0.1/32 dev tailscale0",
		"ip route add 100.64.0.0/10 dev tailscale0 table 52",
		"ip rule add pref 12500 to 100.64.0.0/10 lookup 52",
		"ip link add wlan0 type dummy",
		"ip link set wlan0 up",
		"ip addr add 10.252.2.3/15 dev wlan0",
		"ip route add default dev wlan0 table 2024",
		"ip link add tun0 type dummy",
		"ip link set tun0 up",
		"ip addr add 10.0.0.5/32 dev tun0",
		"ip route add 100.80.0.0/16 dev tun0 table 2025",
		"ip rule add pref 12400 to 192.0.2.1 lookup 52",
		"iptables -N ts-input",
		"iptables -A ts-input -s 100.64.0.0/10 ! -i tailscale0 -j DROP",
	} {
		sh(line)
	}
	apply := func(count int, args ...string) {
		res, err := run(dir, names, args)
		if err != nil || res.Active != count {
			t.Fatalf("run(%v) = %+v, %v; want %d active", args, res, err, count)
		}
		rules, chain := sh("ip rule"), sh("iptables -S ts-input")
		if strings.Count(rules, "12400:") != count+1 || strings.Count(chain, tag) != count || !strings.Contains(chain, "-j DROP") {
			t.Fatalf("kernel state after %v:\n%s\n%s", args, rules, chain)
		}
	}
	check := func(proto, port int, dst [4]byte, src string) {
		fd, err := syscall.Socket(syscall.AF_INET, proto|syscall.SOCK_NONBLOCK, 0)
		if err != nil {
			t.Fatal(err)
		}
		defer syscall.Close(fd)
		if err := syscall.Connect(fd, &syscall.SockaddrInet4{Port: port, Addr: dst}); err != nil && err != syscall.EINPROGRESS {
			t.Fatalf("connect %v:%d: %v", dst, port, err)
		}
		a, err := syscall.Getsockname(fd)
		if err != nil {
			t.Fatal(err)
		}
		b := a.(*syscall.SockaddrInet4).Addr
		if net.IP(b[:]).String() != src {
			t.Fatalf("%v:%d from %v, want %s", dst, port, net.IP(b[:]), src)
		}
	}
	quad := quad100.As4()
	cfg := campus + "\n100.80.0.0/16 tun0 udp 5353"
	apply(4, "set", cfg)
	partlyDisabled := "off " + cfg
	apply(1, "set", partlyDisabled)
	apply(1, "sync")
	apply(0, "set", "paused\n"+partlyDisabled)
	apply(0, "sync")
	apply(0, "show")
	apply(1, "set", partlyDisabled)
	apply(4, "set", cfg)
	t.Log(sh("iptables -S ts-input"))
	apply(4, "sync")
	for _, p := range []int{80, 443, 801} {
		check(syscall.SOCK_STREAM, p, quad, "10.252.2.3")
	}
	check(syscall.SOCK_DGRAM, 5353, [4]byte{100, 80, 0, 4}, "10.0.0.5")
	check(syscall.SOCK_DGRAM, 53, quad, "100.88.0.1")
	check(syscall.SOCK_STREAM, 53, quad, "100.88.0.1")
	check(syscall.SOCK_DGRAM, 443, quad, "100.88.0.1")
	check(syscall.SOCK_STREAM, 80, [4]byte{100, 100, 100, 101}, "100.88.0.1")
	if _, err := run(dir, names, []string{"set", "broken"}); err == nil {
		t.Fatal("invalid edit accepted")
	}
	apply(4, "show")
	if wifiSubnet() != "10.252.0.0/15" {
		t.Fatalf("wrong Wi-Fi subnet %q", wifiSubnet())
	}
	// A failed configuration write must restore the previous live policy.
	cfgPath := filepath.Join(dir, "bypass.conf")
	blocked := cfgPath + ".new"
	if err := os.Mkdir(blocked, 0700); err != nil {
		t.Fatal(err)
	}
	if _, err := run(dir, names, []string{"set", "100.100.100.100 wlan0 tcp 8080"}); err == nil {
		t.Fatal("write should have failed")
	}
	if err := os.Rename(blocked, cfgPath+".blocked"); err != nil {
		t.Fatal(err)
	}
	apply(4, "show")
	check(syscall.SOCK_STREAM, 80, quad, "10.252.2.3")
	check(syscall.SOCK_STREAM, 8080, quad, "100.88.0.1")
	if err := os.MkdirAll(filepath.Join(dir, "run"), 0700); err != nil {
		t.Fatal(err)
	}
	wanted := filepath.Join(dir, "run/daemon.wanted")
	if err := os.WriteFile(wanted, []byte("stopped"), 0600); err != nil {
		t.Fatal(err)
	}
	apply(0, "sync")
	if err := os.WriteFile(wanted, []byte("running"), 0600); err != nil {
		t.Fatal(err)
	}
	apply(4, "sync")
	sh("iptables -F ts-input")
	sh("iptables -A ts-input -s 100.64.0.0/10 ! -i tailscale0 -j DROP")
	apply(4, "sync")
	sh("ip link set wlan0 down")
	apply(1, "sync")
	check(syscall.SOCK_STREAM, 80, quad, "100.88.0.1")
	sh("ip link set wlan0 up")
	sh("ip route replace default dev wlan0 table 2024")
	apply(4, "sync")
	apply(1, "set", strings.ReplaceAll(cfg, "10.252.0.0/15", "172.16.0.0/16"))
	apply(0, "clear")
	apply(1, "sync")
	apply(0, "set", "")
}
