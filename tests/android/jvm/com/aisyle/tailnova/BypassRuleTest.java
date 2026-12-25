// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

import java.util.List;

/** Plain JVM regression tests for the editor's persisted line format. */
public final class BypassRuleTest {
	public static void main(String[] args) {
		String old = "10.20.0.0/16 wlan0@192.168.1.0/24 tcp 80,443";
		List<String> rows = BypassRule.lines("\n" + old + "\r\n");
		BypassRule parsed = BypassRule.from(rows.get(0));
		check(parsed.enabled, "parsed row must be enabled");
		check(parsed.invalidField() == BypassRule.InvalidField.NONE, "parsed row must be valid");
		check(new BypassRule("server", "wlan0", "", "tcp", "80").invalidField()
				== BypassRule.InvalidField.DESTINATION, "destination validation");
		check(new BypassRule("192.0.2.1", "", "", "tcp", "80").invalidField()
				== BypassRule.InvalidField.DEVICE, "device validation");
		check(new BypassRule("192.0.2.1", "wlan0", "wifi", "tcp", "80").invalidField()
				== BypassRule.InvalidField.SCOPE, "scope validation");
		check(new BypassRule("192.0.2.1", "wlan0", "", "", "80").invalidField()
				== BypassRule.InvalidField.PROTOCOL, "protocol validation");
		check(new BypassRule("192.0.2.1", "wlan0", "", "tcp", "80-90").invalidField()
				== BypassRule.InvalidField.PORTS, "port validation");
		String disabled = BypassRule.changed(rows, 0, parsed.enabled(false));
		check(disabled.equals("off " + old), "disable prefix");
		String paused = BypassRule.config(disabled, true);
		check(BypassRule.paused(paused), "paused prefix");
		BypassRule saved = BypassRule.from(BypassRule.lines(paused).get(0));
		check(!saved.enabled && BypassRule.changed(rows, 0, saved.enabled(true)).equals(old), "disabled round trip");
		check(BypassRule.config("", true).isEmpty(), "empty config is not paused");
		check(parsed.device.equals("wlan0") && parsed.subnet.equals("192.168.1.0/24"), "interface and scope");
		check(BypassRule.changed(rows, 0, parsed).equals(old), "unchanged row");
		BypassRule vpn = new BypassRule("100.80.0.2", "tun0", "", "udp", "53， 5353");
		String updated = BypassRule.changed(rows, -1, vpn);
		check(updated.equals(old + "\n100.80.0.2 tun0 udp 53,5353"), "normalized append");
		check(rows.size() == 1, "original list must stay unchanged");
		rows = BypassRule.lines(updated);
		BypassRule edit = new BypassRule("192.168.1.1", "eth0", "", "tcp", "22");
		String edited = BypassRule.changed(rows, 0, edit);
		check(edited.equals("192.168.1.1 eth0 tcp 22\n100.80.0.2 tun0 udp 53,5353"), "replace row");
		check(BypassRule.changed(BypassRule.lines(edited), 1, null).equals("192.168.1.1 eth0 tcp 22"), "delete row");
		check(BypassRule.changed(BypassRule.lines(old), 0, null).isEmpty(), "delete last row");
		check(!new BypassRule("1.2.3.4", "tun0", "", "udp", "53\n1.1.1.1 wlan0 tcp 22").validFields(),
				"newline injection");
		check(!new BypassRule("1.2.3.4", "tun0@other", "", "tcp", "22").validFields(), "two scopes");
		check(!new BypassRule("1.2.3.4", "tun0", "", "tcp", "").validFields(), "empty ports");
		try {
			BypassRule.changed(rows, 0, new BypassRule("server", "wlan0", "", "tcp", "80"));
			throw new AssertionError("accepted invalid replacement");
		} catch (IllegalArgumentException expected) {
			// Expected: invalid rows must not reach the saved configuration.
		}
		BypassRule rule = BypassRule.from("10.0.0.1 wlan0 tcp 80");
		check(rule.sameDefinition(rule.enabled(false)), "enabled-only update keeps the row");
		check(!rule.sameDefinition(BypassRule.from("10.0.0.2 wlan0 tcp 80")), "changed rule needs a different row");
		System.out.println("PASS BypassRule");
	}
}
