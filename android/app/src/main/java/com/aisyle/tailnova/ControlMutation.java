// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

/** A single pending control write, with its optimistic switch state. */
final class ControlMutation {
	private String key;
	private Boolean requested;

	boolean active() { return key != null; }

	boolean begin(String key, Boolean requested) {
		if (active()) return false;
		this.key = key;
		this.requested = requested;
		return true;
	}

	boolean shown(String key, boolean confirmed) {
		return this.key != null && this.key.equals(key) && requested != null ? requested : confirmed;
	}

	void clear() { key = null; requested = null; }
}
