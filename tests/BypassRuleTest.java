// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.util.List;

/** Plain JVM regression tests for the editor's persisted line format. */
public final class BypassRuleTest {
	private static void check(boolean condition) {
		if (!condition) throw new AssertionError();
	}

	public static void main(String[] args) {
		String old = "10.20.0.0/16 wlan0@192.168.1.0/24 tcp 80,443";
		List<String> rows = BypassRule.lines("\n" + old + "\r\n");
		BypassRule parsed = BypassRule.from(rows.get(0));
		check(parsed.enabled);
		check(parsed.invalidField() == BypassRule.InvalidField.NONE);
		check(new BypassRule("server", "wlan0", "", "tcp", "80").invalidField()
				== BypassRule.InvalidField.DESTINATION);
		check(new BypassRule("192.0.2.1", "", "", "tcp", "80").invalidField()
				== BypassRule.InvalidField.DEVICE);
		check(new BypassRule("192.0.2.1", "wlan0", "wifi", "tcp", "80").invalidField()
				== BypassRule.InvalidField.SCOPE);
		check(new BypassRule("192.0.2.1", "wlan0", "", "", "80").invalidField()
				== BypassRule.InvalidField.PROTOCOL);
		check(new BypassRule("192.0.2.1", "wlan0", "", "tcp", "80-90").invalidField()
				== BypassRule.InvalidField.PORTS);
		String disabled = BypassRule.changed(rows, 0, parsed.enabled(false));
		check(disabled.equals("off " + old));
		String paused = BypassRule.config(disabled, true);
		check(BypassRule.paused(paused));
		BypassRule saved = BypassRule.from(BypassRule.lines(paused).get(0));
		check(!saved.enabled && BypassRule.changed(rows, 0, saved.enabled(true)).equals(old));
		check(BypassRule.config("", true).isEmpty());
		check(parsed.device.equals("wlan0") && parsed.subnet.equals("192.168.1.0/24"));
		check(BypassRule.changed(rows, 0, parsed).equals(old));
		BypassRule vpn = new BypassRule("100.80.0.2", "tun0", "", "udp", "53， 5353");
		String updated = BypassRule.changed(rows, -1, vpn);
		check(updated.equals(old + "\n100.80.0.2 tun0 udp 53,5353"));
		check(rows.size() == 1);
		rows = BypassRule.lines(updated);
		BypassRule edit = new BypassRule("192.168.1.1", "eth0", "", "tcp", "22");
		String edited = BypassRule.changed(rows, 0, edit);
		check(edited.equals("192.168.1.1 eth0 tcp 22\n100.80.0.2 tun0 udp 53,5353"));
		check(BypassRule.changed(BypassRule.lines(edited), 1, null).equals("192.168.1.1 eth0 tcp 22"));
		check(BypassRule.changed(BypassRule.lines(old), 0, null).isEmpty());
		check(!new BypassRule("1.2.3.4", "tun0", "", "udp", "53\n1.1.1.1 wlan0 tcp 22").validFields());
		check(!new BypassRule("1.2.3.4", "tun0@other", "", "tcp", "22").validFields());
		check(!new BypassRule("1.2.3.4", "tun0", "", "tcp", "").validFields());
		System.out.println("Bypass editor tests passed");
	}
}
