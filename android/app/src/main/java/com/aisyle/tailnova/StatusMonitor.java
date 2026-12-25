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
	private boolean active, reading, again;
	private Runnable refreshCompleted;
	private volatile String previous;
	private volatile int generation;
	private Process subscription;
	private String metadata;
	private int backoff;
	private Class<?> reportedFailure;

	StatusMonitor(Handler ui, Listener listener) {
		this.ui = ui;
		this.listener = listener;
	}

	void start() {
		active = true;
		refresh();
	}

	void stop() {
		active = again = false;
		refreshCompleted = null;
		ui.removeCallbacks(retry);
		disconnect();
		previous = null;
		reportedFailure = null;
	}

	private void disconnect() {
		++generation;
		metadata = null;
		if (subscription != null) subscription.destroy();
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

	void invalidate() { previous = null; }

	void serviceChanged(JSONObject doc) {
		if (!active) return;
		ui.removeCallbacks(retry);
		disconnect();
		backoff = 2_000;
		reportedFailure = null;
		listener.updated(doc);
		if (reading) again = true;
		else follow(doc);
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
		if (meta.equals(metadata)) return;
		disconnect();
		metadata = meta;
		int token = generation;
		new Thread(() -> {
			Process process = null;
			try {
				Process channel = Root.channel(Root.Channel.watch);
				process = channel;
				ui.post(() -> {
					if (token == generation) subscription = channel;
					else channel.destroy();
				});
				if (token != generation) return;
				channel.getOutputStream().write(meta.getBytes(StandardCharsets.UTF_8));
				channel.getOutputStream().flush();
				try (BufferedReader events = new BufferedReader(
						new InputStreamReader(channel.getInputStream(), StandardCharsets.UTF_8))) {
					while (generation == token) {
						String raw = events.readLine();
						if (raw == null) break;
						if (raw.equals(previous)) continue;
						JSONObject snapshot = Api.parseObject(raw);
						ui.post(() -> {
							if (token != generation || raw.equals(previous)) return;
							if (reading) {
								again = true;
								return;
							}
							backoff = 2_000;
							reportedFailure = null;
							listener.updated(snapshot);
							previous = raw;
						});
					}
				}
			} catch (Exception ignored) {
				// Recheck the module after EOF, a malformed snapshot or a core restart.
			} finally {
				if (process != null) process.destroy();
				ui.post(() -> {
					if (token != generation) return;
					disconnect();
					reconnect();
				});
			}
		}, "tailnova-watch").start();
	}

	private void request(boolean explicit) {
		if (!active) return;
		ui.removeCallbacks(retry);
		if (reading) {
			again = true;
			return;
		}
		reading = true;
		new Thread(() -> {
			try {
				String raw = Api.statusDocument();
				JSONObject doc = Api.parseObject(raw);
				ui.post(() -> finish(raw, doc, null, explicit));
			} catch (Exception error) {
				ui.post(() -> finish(null, null, error, explicit));
			}
		}, "tailnova-status").start();
	}

	private void finish(String raw, JSONObject doc, Exception error, boolean explicit) {
		reading = false;
		if (!active) return;
		if (again) {
			again = false;
			refresh();
			return;
		}
		Runnable completed = refreshCompleted;
		refreshCompleted = null;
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
			if (completed != null) completed.run();
		}
	}
}
