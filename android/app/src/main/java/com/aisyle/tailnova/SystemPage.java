// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle
package com.aisyle.tailnova;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONObject;

final class SystemPage {
	private final MainActivity host;
	private final CoreUpdate updates;
	void detach() { updates.detach(); }

	SystemPage(MainActivity host) {
		this.host = host;
		updates = new CoreUpdate(host);
	}

	private static final String GITHUB_URL = "https://github.com/AISYLE5/TailNova";
	private static final String DNS_CONSOLE_URL = "https://login.tailscale.com/admin/dns";
	private static final String CONSOLE_URL = "https://login.tailscale.com/admin/machines";
	private void deviceInfo(JSONObject st) {
		LinearLayout info = host.group(host.pSystem, host.getString(R.string.device_info));
		View name = host.action(info, R.drawable.ic_device, host.getString(R.string.device_name), "—", null);
		addressRow(info, R.string.ipv4, false, st);
		addressRow(info, R.string.ipv6, true, st);
		View exit = host.action(info, R.drawable.ic_globe, host.getString(R.string.system_exit_node), "—", null);
		host.bind(MainActivity.TAB_SYSTEM, st, snapshot -> {
			JSONObject self = snapshot.optJSONObject("self");
			String hostname = self == null ? "" : self.optString("host");
			MainActivity.setSubtitle(name, hostname.isEmpty() ? host.getString(R.string.this_device) : hostname);
			String node = host.networkPage.systemExitLabel(snapshot);
			exit.setVisibility(node.isEmpty() ? View.GONE : View.VISIBLE);
			MainActivity.setSubtitle(exit, node);
		});
	}

	private void addressRow(LinearLayout info, int label, boolean ipv6, JSONObject st) {
		LinearLayout row = host.copyRow(info, R.drawable.ic_route, label);
		String copyLabel = host.getString(R.string.system_copy_address, host.getString(label));
		host.bind(MainActivity.TAB_SYSTEM, st, snapshot -> {
			String address = host.tsAddress(snapshot, ipv6);
			MainActivity.setCopyValue(row, address);
			row.setContentDescription(address.isEmpty() ? null : copyLabel + " " + address);
		});
	}

	void build(JSONObject st) {
		host.pSystem.removeAllViews();
		detach();

		deviceInfo(st);

		// The daemon lives with the rest of the system controls. It used to
		// be repeated on the Send screen as well, which put two Start/Stop
		// switches in front of the one thing Send is for.
		LinearLayout d = host.group(host.pSystem, host.getString(R.string.services));
		Ui.Toggle serviceSwitch = host.addSwitch(d, R.drawable.ic_power, host.getString(R.string.service),
				host.getString(R.string.service_sub), MainActivity.daemonUp(st) || MainActivity.daemonStarting(st),
				on -> host.service(on ? "start" : "stop"));
		host.bind(MainActivity.TAB_SYSTEM, st, snapshot -> {
			serviceSwitch.setChecked(host.controlMutation.shown("service", MainActivity.daemonUp(snapshot) || MainActivity.daemonStarting(snapshot)));
			host.setRowEnabled(serviceSwitch, !host.controlMutation.active(), true);
		});
		host.action(d, R.drawable.ic_refresh, host.getString(R.string.restart), null, v -> host.service("restart"));

		LinearLayout a1 = host.group(host.pSystem, host.getString(R.string.account));
		TextView account = host.value(a1, R.drawable.ic_person, host.getString(R.string.tailnet), "");
		host.bind(MainActivity.TAB_SYSTEM, st, snapshot -> {
			String name = tailnetName(snapshot);
			MainActivity.setText(account, name.isEmpty() ? host.getString(R.string.not_signed_in) : name);
		});
		host.action(a1, R.drawable.ic_globe, host.getString(R.string.console), null, v -> host.open(CONSOLE_URL));
		host.action(a1, R.drawable.ic_globe, host.getString(R.string.dns_open_console), null, v -> host.open(DNS_CONSOLE_URL));
		View sign = host.action(a1, R.drawable.ic_logout, "", null, v -> {
			if (host.status != null && tailnetName(host.status).isEmpty()) host.doLogin(); else confirmSignOut();
		});
		host.bind(MainActivity.TAB_SYSTEM, st, snapshot -> MainActivity.setText(sign.findViewById(R.id.rowTitle),
				host.getString(tailnetName(snapshot).isEmpty() ? R.string.sign_in : R.string.sign_out)));

		LinearLayout u = host.group(host.pSystem, host.getString(R.string.software));
		TextView module = host.value(u, R.drawable.ic_settings, host.getString(R.string.module_version), "");
		TextView version = host.value(u, R.drawable.ic_terminal, host.getString(R.string.tailscaled_version), "");
		host.bind(MainActivity.TAB_SYSTEM, st, snapshot -> {
			MainActivity.setText(module, snapshot.optString("module", "—"));
			MainActivity.setText(version, snapshot.optString("version", "—"));
		});
		View updateRow = host.action(u, R.drawable.ic_download, host.getString(R.string.check_updates),
				host.getString(R.string.update_check_hint), v -> updates.check());
		updates.attach(updateRow);
		host.bind(MainActivity.TAB_SYSTEM, st, updates::render);
		host.action(u, R.drawable.ic_globe, host.getString(R.string.github_link), null, v -> host.open(GITHUB_URL));
	}

	private static String tailnetName(JSONObject st) {
		JSONObject tailnet = st == null ? null : st.optJSONObject("tailnet");
		return tailnet == null ? "" : tailnet.optString("name", "");
	}

	private void confirmSignOut() {
		String account = host.account(), session = host.session();
		if (account.isEmpty() || session.isEmpty()) return;
		Sheet.confirm(host, host.getString(R.string.sign_out),
				host.getString(R.string.sign_out_confirm),
				host.getString(R.string.sign_out), () -> {
					if (host.isDestroyed() || host.isFinishing() || !account.equals(host.account()) || !session.equals(host.session())) {
						host.toast(host.getString(R.string.send_account_changed)); return;
					}
					new Thread(() -> {
						try {
							Api.logout(account, session);
							host.ui.post(() -> {
								host.toast(host.getString(R.string.signed_out));
								host.refresh();
							});
						} catch (Exception e) {
							host.ui.post(() -> host.toast(host.getString(R.string.failed,
									host.errorText(e))));
						}
					}).start();
				});
	}
}
