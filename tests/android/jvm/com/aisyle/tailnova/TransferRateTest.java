// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

public final class TransferRateTest {
	public static void main(String[] args) {
		TransferRate meter = new TransferRate();
		check(meter.sample(0, 1_000_000_000L) < 0, "no invented speed at the start");
		check(meter.sample(1024, 2_000_000_000L) == 1024, "first interval");
		check(meter.sample(3072, 2_500_000_000L) == 4096, "recent rate, not lifetime average");
		check(meter.sample(3072, 3_500_000_000L) == 0, "stationary transfer");
		check(meter.sample(0, 4_500_000_000L) < 0, "reset when byte count decreases");
		check(meter.sample(1024, 4_500_000_000L) < 0, "no division by zero");
		System.out.println("PASS TransferRate");
	}
}
