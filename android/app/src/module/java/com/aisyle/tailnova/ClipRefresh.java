// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.util.concurrent.Callable;

/** One bounded opportunity to notify an IME that missed a locked write. */
final class ClipRefresh {
	interface Platform {
		long now();
		boolean owner() throws Exception;
		boolean locked() throws Exception;
		boolean put(String text, String token, String expected, long deadline) throws Exception;
		Runnable schedule(Runnable task, long delay);
		default AutoCloseable onLockChange(Runnable wake) throws Exception { return null; }
	}

	private final Platform platform;
	private long generation, scheduled;
	private Runnable cancelTimer;
	private AutoCloseable observer;
	private boolean authorizing;
	private String text, token;
	private long expires, delay;
	private Callable<Boolean> authorized;

	ClipRefresh(Platform platform) { this.platform = platform; }

	private void clear() {
		generation++;
		authorizing = false;
		cancelScheduled();
		if (observer != null) {
			try { observer.close(); } catch (Exception ignored) {}
			observer = null;
		}
		text = token = null;
		authorized = null;
	}

	synchronized boolean write(String value, String marker, long remaining, Callable<Boolean> check) throws Exception {
		long deadline = platform.now() + Math.min(remaining, 120000L);
		boolean locked = false;
		try { locked = platform.locked(); } catch (Exception ignored) { /* direct write only */ }
		if (deadline <= platform.now()) return false;
		if (!platform.put(value, locked ? marker : null, null, deadline)) return false;
		clear();
		if (!locked || deadline <= platform.now()) return true;
		text = value;
		token = marker;
		expires = deadline;
		delay = 750;
		authorized = check;
		long id = generation;
		try { observer = platform.onLockChange(() -> wake(id)); }
		catch (Exception | LinkageError unavailable) { observer = null; }
		schedule(id, delay);
		return true;
	}

	private void cancelScheduled() {
		scheduled++;
		if (cancelTimer != null) { cancelTimer.run(); cancelTimer = null; }
	}

	private synchronized void wake(long id) {
		if (id == generation && !authorizing) schedule(id, 0);
	}

	private void schedule(long id, long wait) {
		// Only generation/sequence are captured; replacement cancels the old
		// timer and detaches the temporary lock observer.
		cancelScheduled();
		long sequence = scheduled;
		try {
			cancelTimer = platform.schedule(() -> poll(id, sequence),
					Math.min(wait, Math.max(0, expires - platform.now())));
		} catch (RuntimeException unavailable) { clear(); }
	}

	private void poll(long id, long sequence) {
		Callable<Boolean> check;
		try {
			synchronized (this) {
				if (id != generation || sequence != scheduled || authorizing) return;
				cancelTimer = null;
				if (platform.now() >= expires || !platform.owner()) { clear(); return; }
				if (platform.locked()) {
					// Successful event registration avoids frequent polling.
					// Still check periodically in case an OEM misses a callback.
					delay = observer != null ? 10000 : Math.min(3000, delay * 2);
					schedule(id, delay);
					return;
				}
				authorizing = true;
				check = authorized;
			}
			// Fresh network status can take seconds. A newer message must not wait for it.
			boolean allowed = check.call();
			synchronized (this) {
				if (id != generation) return;
				try {
					if (allowed && platform.owner() && !platform.locked() && platform.now() < expires)
						platform.put(text, null, token, expires);
				} finally { clear(); }
			}
		} catch (Exception ignored) {
			synchronized (this) { if (id == generation) clear(); }
		}
	}
}
