// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

public final class NavPositionTest {
	private static void check(boolean condition, String message) {
		if (!condition) throw new AssertionError(message);
	}

	public static void main(String[] args) {
		NavPosition p = new NavPosition(8);
		check(!p.move(100, 20), "no down");
		p.begin(120, 30);
		check(!p.move(126, 32), "tap jitter");
		check(p.end(false, 1) == -1, "ordinary tap goes to the child");
		p.begin(120, 30);
		check(!p.move(125, 45), "vertical motion");
		check(!p.move(250, 48), "cannot steal a vertical gesture");

		p.begin(40, 25);
		check(p.move(75, 25), "horizontal drag");
		check(p.move(42, 25), "drag remains captured when reversing");
		check(p.end(false, 2) == 2, "commit on release");
		check(p.end(false, 1) == -1, "commit only once");
		p.begin(40, 25);
		p.move(190, 30);
		check(p.end(true, 2) == -1, "system cancellation");
		p.begin(40, 25);
		p.move(190, 30);
		check(p.end(false, -1) == -1, "released outside");

		for (int width : new int[]{196, 310, 1080}) {
			for (int i = 0; i < 4; i++) {
				float x = (i + 0.5f) * width / 4f;
				check(NavPosition.index(x, width, 4, false) == i, "tab center");
				check(NavPosition.index(x, width, 4, true) == 3 - i, "RTL tab center");
				check(NavPosition.center(x, width, 4) == x, "snap alignment");
			}
			check(NavPosition.index(-90, width, 4, false) == 0, "left edge");
			check(NavPosition.index(width + 90, width, 4, false) == 3, "right edge");
			check(NavPosition.center(-1, width, 4) == width / 8f, "left clip");
			check(NavPosition.center(width, width, 4) == width * 7f / 8f, "right clip");
		}
		System.out.println("NavPosition: PASS");
	}
}
