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
	private boolean cleaning;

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
			// Wake provider waiters before any potentially blocking cleanup hook.
			notifyAll();
			pending = new ArrayList<>(hooks);
			hooks.clear();
			cleaning = !pending.isEmpty();
		}
		if (!pending.isEmpty()) {
			Thread worker = new Thread(() -> {
				try {
					// Transfer cancellation precedes potentially blocked provider cleanup.
					for (int i = pending.size() - 1; i >= 0; i--) run(pending.get(i));
				} finally {
					synchronized (this) { cleaning = false; notifyAll(); }
				}
			}, "tailnova-send-cancel");
			worker.setDaemon(true);
			worker.start();
		}
		return true;
	}
	synchronized void awaitCleanup() {
		while (cleaning) {
			try { wait(); }
			catch (InterruptedException ignored) { }
		}
	}

	private static void run(Runnable hook) {
		try { hook.run(); } catch (RuntimeException ignored) {}
	}
}
