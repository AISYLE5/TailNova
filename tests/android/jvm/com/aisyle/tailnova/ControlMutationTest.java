// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

public final class ControlMutationTest {
	public static void main(String[] args) {
		ControlMutation m = new ControlMutation();
		check(m.begin("dns", true) && m.shown("dns", false) && !m.shown("routes", false), "pending write isolated");
		check(!m.begin("routes", true), "serialize mutations");
		m.clear();
		check(!m.active() && !m.shown("dns", false), "failure restores confirmed value");
		PageAvailability slow = PageAvailability.READY.afterFailure(true);
		check(slow.allows(1) && !slow.allows(2) && !slow.allows(3), "verified slow module permits only local bypass");
		check(!slow.afterFailure(false).allows(1) && !PageAvailability.LOADING.afterFailure(true).allows(1),
				"unverified or disconnected module cannot mutate bypass");

		System.out.println("PASS ControlMutation");
	}
}
