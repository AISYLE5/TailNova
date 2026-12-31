// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.view.View;
import org.json.JSONObject;
import java.text.DateFormat;
import java.util.Date;

final class CoreUpdate {
	private final MainActivity host;
	private View row;
	private int operation;
	private JSONObject snapshot;

	CoreUpdate(MainActivity host) { this.host = host; }
	void attach(View row) { this.row = row; }
	void detach() { row = null; }
	void check() { request(null); }

	private String waiting(JSONObject result) {
		String date = DateFormat.getDateTimeInstance().format(new Date(result.optLong("installAfter") * 1000L));
		return host.getString(R.string.update_waiting, result.optString("latest"), date);
	}

	void render(JSONObject result) {
		snapshot = result;
		if (row == null) return;
		row.setEnabled(operation == 0);
		String hint = host.getString(R.string.update_check_hint);
		if (operation != 0) hint = host.getString(operation);
		else if (result != null && result.optBoolean("available"))
			hint = result.optBoolean("installable")
					? host.getString(R.string.update_available, result.optString("latest")) : waiting(result);
		MainActivity.setSubtitle(row, hint);
	}

	private void request(String version) {
		if (operation != 0 || host.isDestroyed() || host.isFinishing()) return;
		operation = version == null ? R.string.checking : R.string.update_installing;
		render(snapshot);
		new Thread(() -> {
			try {
				JSONObject result = Api.update(version);
				host.runOnUiThread(() -> finish(result, null));
			} catch (Exception error) {
				host.runOnUiThread(() -> finish(null, error));
			}
		}, "tailnova-update").start();
	}

	private void finish(JSONObject result, Exception error) {
		operation = 0;
		if (host.isDestroyed() || host.isFinishing()) return;
		if (error != null) {
			render(snapshot);
			host.toast(host.getString(R.string.failed, host.errorText(error)));
			host.refresh();
			return;
		}
		String current = result.optString("current");
		String next = result.optString("latest");
		boolean installed = result.optBoolean("updated");
		render(installed ? null : result);
		if (installed) {
			host.toast(host.getString(R.string.update_done, current, result.optString("after")));
			host.refresh();
		} else if (!result.optBoolean("available")) {
			host.toast(host.getString(R.string.update_unchanged, current));
		} else if (!result.optBoolean("installable")) {
			host.toast(waiting(result));
		} else if (row != null && row.isShown()) {
			Sheet.confirm(host, host.getString(R.string.install_update, next),
					host.getString(R.string.update_confirm, current, next),
					host.getString(R.string.install_update, next), () -> request(next));
		}
	}
}
