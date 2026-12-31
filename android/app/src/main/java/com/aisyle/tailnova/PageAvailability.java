// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

/** Navigation access based on verified module responses, not Root alone. */
enum PageAvailability {
	LOADING, READY, BYPASS_ONLY, UNAVAILABLE;

	boolean allows(int tab) {
		return tab >= 0 && tab < 4 && (tab == 0 || this == READY
				|| (tab == 1 && this == BYPASS_ONLY));
	}

	PageAvailability afterFailure(boolean slow) {
		return slow && (this == READY || this == BYPASS_ONLY) ? BYPASS_ONLY : UNAVAILABLE;
	}
}
