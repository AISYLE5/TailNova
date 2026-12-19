// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.net.ConnectivityManager;
import android.net.Network;
import android.os.Handler;
import java.util.Objects;
import org.json.JSONObject;

/** Foreground only. Network changes and manual refreshes share one outstanding read. */
final class StatusMonitor {
	interface Listener {
		void updated(JSONObject status);
		void failed(Exception error);
	}

	private final Handler ui;
	private final Listener listener;
	private final Runnable poll = () -> request(false);
	private ConnectivityManager manager;
	private Network current;
	private boolean active, reading, again;
	private String previous;

	StatusMonitor(Handler ui, Listener listener) {
		this.ui = ui;
		this.listener = listener;
	}

	private final ConnectivityManager.NetworkCallback changes = new ConnectivityManager.NetworkCallback() {
		@Override public void onAvailable(Network network) { changed(network); }
		@Override public void onLost(Network network) {
			if (network.equals(current)) changed(null);
		}

		private void changed(Network network) {
			if (!active || Objects.equals(network, current)) return;
			current = network;
			schedule(300);
		}
	};

	void start(ConnectivityManager cm) {
		active = true;
		manager = cm;
		if (cm != null) {
			current = cm.getActiveNetwork();
			cm.registerDefaultNetworkCallback(changes, ui);
		}
		refresh();
	}

	void stop() {
		active = again = false;
		ui.removeCallbacks(poll);
		if (manager != null) manager.unregisterNetworkCallback(changes);
		manager = null;
	}

	void refresh() { request(true); }
	void invalidate() { previous = null; }

	private void schedule(long delay) {
		ui.removeCallbacks(poll);
		ui.postDelayed(poll, delay);
	}

	private void request(boolean explicit) {
		if (!active) return;
		ui.removeCallbacks(poll);
		if (reading) {
			again = true;
			return;
		}
		reading = true;
		String last = explicit ? null : previous;
		new Thread(() -> {
			try {
				String raw = Api.statusDocument();
				JSONObject doc = raw.equals(last) ? null : Api.parseObject(raw);
				ui.post(() -> finish(raw, doc, null, explicit));
			} catch (Exception error) {
				ui.post(() -> finish(null, null, error, explicit));
			}
		}, "tailbridge-status").start();
	}

	private void finish(String raw, JSONObject doc, Exception error, boolean explicit) {
		reading = false;
		if (!active) return;
		if (again) {
			again = false;
			refresh();
			return;
		}
		if (doc != null) {
			listener.updated(doc);
			previous = raw;
		} else if (explicit && error != null) {
			previous = null;
			listener.failed(error);
		}
		// Schedule from completion, so slow root commands cannot accumulate.
		schedule(15_000);
	}
}
