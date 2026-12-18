// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"
)

const campus = "100.100.100.100/32 wlan0@10.252.0.0/15 tcp 80,443,801"

func TestConfig(t *testing.T) {
	for _, s := range []string{"off " + campus, "paused\n" + campus, "paused\noff " + campus} {
		if rules, err := parse(s); err != nil || len(rules) != 0 {
			t.Fatal(s, rules, err)
		}
	}
	if _, err := parse("off invalid"); err == nil {
		t.Fatal("invalid disabled rule")
	}
	if _, err := parse("off " + campus + "\n" + campus); err != nil {
		t.Fatal(err)
	}
	if rules, err := parse(campus + "\n192.168.3.0/24 tun0 udp 53"); err != nil || len(rules) != 4 {
		t.Fatal(rules, err)
	}
	for _, s := range []string{"0.0.0.0/0 wlan0 tcp 80", "100.64.0.0/10 wlan0 udp 53", "100.100.100.100 wlan0 tcp 53",
		"1.1.1.1 wlan0;id tcp 80", "1.1.1.1 tailscale0 tcp 80", "1.1.1.1 lo udp 80", "1.1.1.1 tun0 tcp 65536", "1.1.1.1 tun0 udp 0",
		"192.168.0.1/24 wlan0 tcp 443", campus + "\n100.64.0.0/10 tun0 tcp 80", campus + "\nmalformed"} {
		if _, err := parse(s); err == nil {
			t.Fatal("accepted", s)
		}
	}
}

// Run the cross-compiled test with TB_NETNS=1 under busybox unshare -n.
// All device and rule mutations are confined to a fresh network namespace.
func TestPolicy(t *testing.T) {
	if os.Getenv("TB_NETNS") != "1" {
		t.Skip("requires isolated Android network namespace")
	}
	initNS, err := os.Readlink("/proc/1/ns/net")
	selfNS, e := os.Readlink("/proc/self/ns/net")
	if err != nil || e != nil || initNS == selfNS {
		t.Fatal("not isolated")
	}
	cmd := func(s string) string {
		f := strings.Fields(s)
		b, err := exec.Command(f[0], f[1:]...).CombinedOutput()
		if err != nil {
			t.Fatalf("%s: %s %v", s, b, err)
		}
		return string(b)
	}
	dir := os.Getenv("TB_TEST_DIR")
	if dir == "" {
		t.Fatal("set TB_TEST_DIR to a private scratch directory")
	}
	names := filepath.Join(dir, "rt_tables")
	if err = os.WriteFile(names, []byte("2024 wlan0\n2025 tun0\n"), 0600); err != nil {
		t.Fatal(err)
	}
	for _, s := range []string{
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
		cmd(s)
	}
	apply := func(count int, args ...string) {
		res, err := run(dir, names, args)
		if err != nil || res.Active != count {
			t.Fatalf("%v: %+v %v", args, res, err)
		}
		rules := cmd("ip rule")
		chain := cmd("iptables -S ts-input")
		if strings.Count(rules, "12400:") != count+1 || strings.Count(chain, tag) != count || !strings.Contains(chain, "-j DROP") {
			t.Fatal(rules, chain)
		}
	}
	check := func(proto, port int, dst [4]byte, src string) {
		fd, err := syscall.Socket(syscall.AF_INET, proto|syscall.SOCK_NONBLOCK, 0)
		if err != nil {
			t.Fatal(err)
		}
		defer syscall.Close(fd)
		err = syscall.Connect(fd, &syscall.SockaddrInet4{Port: port, Addr: dst})
		if err != nil && err != syscall.EINPROGRESS {
			t.Fatal(err)
		}
		a, err := syscall.Getsockname(fd)
		if err != nil {
			t.Fatal(err)
		}
		b := a.(*syscall.SockaddrInet4).Addr
		if net.IP(b[:]).String() != src {
			t.Fatalf("%v:%d from %v, want %s", dst, port, b, src)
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
	t.Log(cmd("iptables -S ts-input"))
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
	if err = os.Mkdir(cfgPath+".new", 0700); err != nil {
		t.Fatal(err)
	}
	if _, err = run(dir, names, []string{"set", "100.100.100.100 wlan0 tcp 8080"}); err == nil {
		t.Fatal("write should have failed")
	}
	if err = os.Rename(cfgPath+".new", cfgPath+".blocked-"+strconv.FormatInt(time.Now().UnixNano(), 10)); err != nil {
		t.Fatal(err)
	}
	apply(4, "show")
	check(syscall.SOCK_STREAM, 80, quad, "10.252.2.3")
	check(syscall.SOCK_STREAM, 8080, quad, "100.88.0.1")
	if err = os.MkdirAll(filepath.Join(dir, "run"), 0700); err != nil {
		t.Fatal(err)
	}
	wanted := filepath.Join(dir, "run/daemon.wanted")
	if err = os.WriteFile(wanted, []byte("stopped"), 0600); err != nil {
		t.Fatal(err)
	}
	apply(0, "sync")
	if err = os.WriteFile(wanted, []byte("running"), 0600); err != nil {
		t.Fatal(err)
	}
	apply(4, "sync")
	cmd("iptables -F ts-input")
	cmd("iptables -A ts-input -s 100.64.0.0/10 ! -i tailscale0 -j DROP")
	apply(4, "sync")
	cmd("ip link set wlan0 down")
	apply(1, "sync")
	check(syscall.SOCK_STREAM, 80, quad, "100.88.0.1")
	cmd("ip link set wlan0 up")
	cmd("ip route replace default dev wlan0 table 2024")
	apply(4, "sync")
	apply(1, "set", strings.ReplaceAll(cfg, "10.252.0.0/15", "172.16.0.0/16"))
	apply(0, "clear")
	apply(1, "sync")
	apply(0, "set", "")
}
