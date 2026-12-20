// SPDX-License-Identifier: BSD-3-Clause
package bridge

import "testing"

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

func TestSaveConflict(t *testing.T) {
	if _, err := editConfig(campus, []string{"set", "paused\n" + campus, ""}); err == nil || err.Error() != "config-changed" {
		t.Fatal("concurrent change must not be lost", err)
	}
	if next, err := editConfig(campus, []string{"set", "", campus}); err != nil || next != "" {
		t.Fatal("clear matching config", next, err)
	}
}
