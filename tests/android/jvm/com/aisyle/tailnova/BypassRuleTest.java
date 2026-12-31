// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

/** Plain JVM regression tests for the editor's rule definition. */
public final class BypassRuleTest {
	private static BypassRule rule(String dst, String device, String scope, String proto, String ports, String when) {
		return new BypassRule(true, "example", dst, device, scope, proto, ports, when);
	}

	public static void main(String[] args) {
		check(!BypassRule.create().validFields(), "incomplete rule");
		BypassRule valid = rule("10.20.0.0/16", "wlan0", "192.168.1.0/24", "tcp", "80,443", "core");
		check(valid.validFields() && valid.sameDefinition(valid.enabled(false)), "valid rule and toggle");
		check(rule("2001:db8::/64", "system", "fd00::/64", "both", "80，443,8000-8100", "exit").validFields(), "IPv6 and localized ports");
		for (String address : new String[]{"server", "192.168.1.123/24", "2001:db8::1/64", "0.0.0.0/0", "::/0",
				"fe80::1%wlan0", "::ffff:192.0.2.1", "192.168.001.1"})
			check(!BypassRule.network(address), "invalid destination: " + address);
		for (String ports : new String[]{"0", "65536", "80-79", "80,", "", "80\n22", "01"})
			check(!rule("192.0.2.1", "wlan0", "", "tcp", ports, "core").validFields(), "invalid ports: " + ports);
		check(!rule("192.0.2.1", "wlan0", "", "icmp", "80", "core").validFields(), "ICMP no ports");
		check(!rule("192.0.2.1", "", "", "tcp", "80", "core").validFields(), "explicit device");
		check(!rule("192.0.2.1", "wlan0", "wifi", "tcp", "80", "core").validFields(), "invalid local network");

		System.out.println("PASS BypassRule");
	}
}
