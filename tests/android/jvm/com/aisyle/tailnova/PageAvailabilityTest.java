// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

public final class PageAvailabilityTest {
	private static void expect(PageAvailability state, boolean network, boolean settings, boolean system) {
		check(state.allows(0), state + ": Send recovery");
		check(state.allows(1) == network, state + ": Network");
		check(state.allows(2) == settings, state + ": Settings");
		check(state.allows(3) == system, state + ": System");
		check(!state.allows(-1) && !state.allows(4), "invalid tab");
	}

	public static void main(String[] args) {
		expect(PageAvailability.LOADING, false, false, false);
		// Root granted but the guard/module is missing or disconnected.
		expect(PageAvailability.LOADING.afterFailure(false), false, false, false);
		expect(PageAvailability.LOADING.afterFailure(true), false, false, false);
		expect(PageAvailability.READY, true, true, true);
		PageAvailability slow = PageAvailability.READY.afterFailure(true);
		expect(slow, true, false, false);
		expect(slow.afterFailure(true), true, false, false);
		expect(slow.afterFailure(false), false, false, false);
		expect(PageAvailability.READY.afterFailure(false), false, false, false);
		expect(PageAvailability.UNAVAILABLE.afterFailure(true), false, false, false);
		expect(PageAvailability.READY, true, true, true); // Successful retry.
		System.out.println("PASS PageAvailability");
	}
}
