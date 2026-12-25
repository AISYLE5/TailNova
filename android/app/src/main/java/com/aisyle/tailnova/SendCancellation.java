// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/** One send operation; cancel hooks execute off the UI thread. */
final class SendCancellation {
	static final class Cancelled extends IOException {
		final boolean unconfirmed;
		Cancelled(boolean unconfirmed) {
			super("cancelled");
			this.unconfirmed = unconfirmed;
		}
	}

	interface Registration extends AutoCloseable {
		@Override void close();
	}

	private final List<Runnable> hooks = new ArrayList<>();
	private volatile boolean requested;

	boolean requested() { return requested; }

	void check() throws Cancelled {
		if (requested) throw new Cancelled(false);
	}

	Registration onCancel(Runnable action) throws Cancelled {
		synchronized (this) {
			if (!requested) {
				hooks.add(action);
				return () -> { synchronized (this) { hooks.remove(action); } };
			}
		}
		run(action);
		throw new Cancelled(false);
	}

	boolean request() {
		List<Runnable> pending;
		synchronized (this) {
			if (requested) return false;
			requested = true;
			pending = new ArrayList<>(hooks);
			hooks.clear();
		}
		if (!pending.isEmpty()) new Thread(() -> {
			// The inner transfer hook precedes outer provider/copy cleanup.
			for (int i = pending.size() - 1; i >= 0; i--) run(pending.get(i));
		}, "tailnova-send-cancel").start();
		return true;
	}

	private static void run(Runnable hook) {
		try { hook.run(); } catch (RuntimeException ignored) {}
	}
}
