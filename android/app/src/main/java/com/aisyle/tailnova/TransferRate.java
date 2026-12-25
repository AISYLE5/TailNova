// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

/** Rate from actual Taildrop byte notifications, not bytes queued locally. */
final class TransferRate {
	private long previousBytes = -1, previousTime;

	long sample(long bytes, long nowNanos) {
		if (bytes < 0) return -1;
		long rate = -1;
		if (previousBytes >= 0 && bytes >= previousBytes && nowNanos > previousTime)
			rate = (long) Math.min(Long.MAX_VALUE,
					(bytes - previousBytes) * 1_000_000_000.0 / (nowNanos - previousTime));
		previousBytes = bytes;
		previousTime = nowNanos;
		return rate;
	}
}
