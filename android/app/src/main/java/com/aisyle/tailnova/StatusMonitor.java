// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.os.Handler;
import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import org.json.JSONObject;

/** One foreground subscription. Bootstrap, explicit refresh and recovery reuse the control session. */
final class StatusMonitor {
	interface Listener {
		void updated(JSONObject status);
		void failed(Exception error);
	}

	private final Handler ui;
	private final Listener listener;
	private final Runnable retry = () -> request(false);
	private boolean active, reading, again, againExplicit;
	private volatile int readEpoch;
	// One process-wide bootstrap read and one newest pending foreground read.
	private static final java.util.concurrent.ThreadPoolExecutor reads = new java.util.concurrent.ThreadPoolExecutor(
			1, 1, 5, java.util.concurrent.TimeUnit.SECONDS,
			new java.util.concurrent.ArrayBlockingQueue<>(1), task -> {
				Thread thread = new Thread(task, "tailnova-status"); thread.setDaemon(true); return thread;
			}, new java.util.concurrent.ThreadPoolExecutor.DiscardOldestPolicy());
	static { reads.allowCoreThreadTimeOut(true); }
	private Runnable refreshCompleted;
	private String previous;
	private volatile int generation;
	private Process subscription;
	private int backoff;
	private Class<?> reportedFailure;
	private static final class Frame {
		final int generation;
		final String raw;
		final JSONObject snapshot;
		Frame(int generation, String raw, JSONObject snapshot) {
			this.generation = generation; this.raw = raw; this.snapshot = snapshot;
		}
	}
	private Frame latest;
	private Frame pendingRaw;
	private boolean framePosted, parsing;


	StatusMonitor(Handler ui, Listener listener) {
		this.ui = ui;
		this.listener = listener;
	}

	void start() {
		active = true;
		refresh();
	}

	void stop() {
		active = reading = again = againExplicit = false;
		++readEpoch;
		refreshCompleted = null;
		ui.removeCallbacks(retry);
		disconnect();
		previous = null;
		reportedFailure = null;
	}

	private void disconnect() {
		++generation;
		synchronized (this) { latest = pendingRaw = null; }
		Root.destroyLater(subscription);
		subscription = null;
	}

	void refresh() {
		backoff = 2_000;
		request(true);
	}

	/** Completion for a user pull belongs to the requested snapshot, not a watch event. */
	void refresh(Runnable completed) {
		if (!active) { completed.run(); return; }
		refreshCompleted = completed;
		refresh();
	}

	void commandChanged(JSONObject doc) {
		if (!active) return;
		ui.removeCallbacks(retry);
		disconnect();
		backoff = 2_000;
		reportedFailure = null;
		previous = null;
		listener.updated(doc);
		++readEpoch;
		reading = again = againExplicit = false;
		follow(doc);
		completeRefresh();
	}

	private void follow(JSONObject doc) {
		if (doc.optBoolean("bridge")) {
			subscribe(doc);
		} else {
			disconnect();
			String daemon = doc.optString("daemon");
			if ("starting".equals(daemon) || "running".equals(daemon)) reconnect();
		}
	}

	private void reconnect() {
		ui.removeCallbacks(retry);
		ui.postDelayed(retry, backoff);
		backoff = Math.min(60_000, backoff * 2);
	}

	private void subscribe(JSONObject doc) {
		String meta = doc.optString("supervisor") + "\t" + doc.optString("udpPort") + "\t"
				+ doc.optString("adbPort") + "\t" + doc.optString("module") + "\n";
		int token = generation;
		new Thread(() -> {
			Process process = null;
			try {
				Process channel = Root.channel(Root.Channel.watch);
				process = channel;
				ui.post(() -> {
					if (token == generation) subscription = channel;
					else Root.destroyLater(channel);
				});
				if (token != generation) return;
				channel.getOutputStream().write(meta.getBytes(StandardCharsets.UTF_8));
				channel.getOutputStream().flush();
				try (BufferedReader events = new BufferedReader(
						new InputStreamReader(channel.getInputStream(), StandardCharsets.UTF_8))) {
					String lastSeen = null;
					while (generation == token) {
						String raw = Root.readFrame(events);
						if (raw == null) break;
						if (raw.equals(lastSeen)) continue;
						lastSeen = raw;
						offerRaw(new Frame(token, raw, null));
					}
				}
			} catch (Exception ignored) {
				// Recheck the module after EOF, a malformed snapshot or a core restart.
			} finally {
				Root.destroyLater(process);
				ui.post(() -> lostWatch(token));
			}
		}, "tailnova-watch").start();
	}

	private void lostWatch(int token) {
		if (token != generation) return;
		disconnect();
		reconnect();
	}

	// Coalesce raw snapshots before parsing, not just UI delivery. The sole
	// parser exits when the mailbox empties; old Activity generations drop.
	private synchronized void offerRaw(Frame frame) {
		if (frame.generation != generation) return;
		pendingRaw = frame;
		if (parsing) return;
		parsing = true;
		Thread worker = new Thread(() -> {
			while (true) {
				Frame raw;
				synchronized (this) {
					raw = pendingRaw;
					pendingRaw = null;
					if (raw == null) { parsing = false; return; }
				}
				try {
					JSONObject doc = Api.parseStatus(raw.raw);
					offer(new Frame(raw.generation, raw.raw, doc));
				} catch (Exception invalid) {
					ui.post(() -> lostWatch(raw.generation));
				}
			}
		}, "tailnova-status-parser");
		worker.setDaemon(true);
		worker.start();
	}

	// The wire snapshots are complete. Deliver at most one pending callback,
	// replacing stale frames in the mailbox rather than accumulating Handler
	// work on the UI thread. MainActivity still updates each component only if
	// its corresponding fields changed.
	private void offer(Frame frame) {
		synchronized (this) {
			if (frame.generation != generation) return;
			latest = frame;
			if (framePosted) return;
			framePosted = true;
		}
		ui.post(this::drain);
	}
	private void drain() {
		Frame frame;
		synchronized (this) {
			frame = latest;
			latest = null; framePosted = false;
		}
		if (frame == null || !active || frame.generation != generation || frame.raw.equals(previous)) return;
		backoff = 2_000;
		reportedFailure = null;
		previous = frame.raw;
		listener.updated(frame.snapshot);
	}

	private void request(boolean explicit) {
		if (!active) return;
		ui.removeCallbacks(retry);
		if (reading) {
			again = true;
			againExplicit |= explicit;
			return;
		}
		// Reopen the watch from this fresh baseline so an older queued frame
		// cannot overwrite the explicit refresh. No extra polling or parallel
		// full status requests during foreground transitions.
		disconnect();
		reading = true;
		int token = ++readEpoch;
		reads.execute(() -> {
			if (token != readEpoch) return;
			try {
				String raw = Api.statusDocument();
				JSONObject doc = Api.parseStatus(raw);
				ui.post(() -> finish(token, raw, doc, null, explicit));
			} catch (Exception error) {
				ui.post(() -> finish(token, null, null, error, explicit));
			}
		});
	}

	private void finish(int token, String raw, JSONObject doc, Exception error, boolean explicit) {
		if (token != readEpoch) return;
		reading = false;
		if (!active) return;
		if (again) {
			boolean user = againExplicit || explicit;
			again = againExplicit = false;
			request(user);
			return;
		}
		try {
			if (doc != null) {
				reportedFailure = null;
				if (explicit || !raw.equals(previous)) listener.updated(doc);
				previous = raw;
				follow(doc);
				return;
			}
			// A background reconnect can discover that the module or Root access
			// was removed. Revoke page access on the first new failure, without
			// rebuilding the recovery screen on every identical retry.
			if (explicit || reportedFailure != error.getClass()) {
				reportedFailure = error.getClass();
				previous = null;
				listener.failed(error);
			}
			disconnect();
			if (!(error instanceof Root.Denied)) reconnect();
		} finally {
			completeRefresh();
		}
	}

	private void completeRefresh() {
		Runnable completed = refreshCompleted;
		refreshCompleted = null;
		if (completed != null) completed.run();
	}
}
