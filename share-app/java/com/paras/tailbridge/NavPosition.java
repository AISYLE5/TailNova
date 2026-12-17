// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

/** Horizontal scrubbing across a fixed row of equal-width tabs. */
final class NavPosition {
	private final int slop;
	private float downX, downY;
	private boolean tracking;
	boolean dragging;

	NavPosition(int slop) {
		this.slop = slop;
	}

	void begin(float x, float y) {
		downX = x;
		downY = y;
		tracking = true;
		dragging = false;
	}

	boolean move(float x, float y) {
		if (!tracking) return false;
		float dx = Math.abs(x - downX), dy = Math.abs(y - downY);
		if (!dragging && dy > slop && dy > dx) tracking = false;
		if (tracking && dx > slop) dragging = true;
		return dragging;
	}

	static float center(float x, int width, int count) {
		float half = width / (2f * count);
		return Math.max(half, Math.min(width - half, x));
	}

	static int index(float x, int width, int count, boolean rtl) {
		int slot = Math.max(0, Math.min(count - 1, (int) (x * count / width)));
		return rtl ? count - 1 - slot : slot;
	}

	int end(boolean cancel, int preview) {
		int target = dragging && !cancel ? preview : -1;
		tracking = dragging = false;
		return target;
	}
}
