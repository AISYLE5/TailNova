// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.util.concurrent.Callable;

/** One bounded opportunity to notify an IME that missed a locked write. */
final class ClipRefresh {
	interface Platform {
		long now();
		boolean owner() throws Exception;
		boolean locked() throws Exception;
		boolean put(String text, String token, String expected, long deadline) throws Exception;
		void schedule(Runnable task, long delay);
	}

	private final Platform platform;
	private long generation;
	private String text, token;
	private long expires, delay;
	private Callable<Boolean> authorized;

	ClipRefresh(Platform platform) { this.platform = platform; }

	private void clear() {
		generation++;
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
		schedule(generation);
		return true;
	}

	private void schedule(long id) {
		// Only the generation is captured. Replacing the clip drops the old text immediately.
		try { platform.schedule(() -> poll(id), Math.min(delay, Math.max(0, expires - platform.now()))); }
		catch (RuntimeException unavailable) { clear(); }
	}

	private void poll(long id) {
		Callable<Boolean> check;
		try {
			synchronized (this) {
				if (id != generation) return;
				if (platform.now() >= expires || !platform.owner()) { clear(); return; }
				if (platform.locked()) {
					delay = Math.min(3000, delay * 2);
					schedule(id);
					return;
				}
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
