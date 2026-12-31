// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle
package com.aisyle.tailnova;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;
import org.json.JSONArray;

final class NetworkPage {
	private final MainActivity host;

	NetworkPage(MainActivity host) {
		this.host = host;
	}

	private void addBypassRules(LinearLayout exitNode) {
		host.action(exitNode, R.drawable.ic_route, host.getString(R.string.bypass_title),
				host.getString(R.string.bypass_summary), v -> BypassActivity.openList(host));
	}

	void build(JSONObject st) {
		host.pNetwork.removeAllViews();
		if (st == null) {
			// A timed-out, previously verified module can still use its local bypass lane.
			if (host.tabAvailable(MainActivity.TAB_NETWORK)) {
				addBypassRules(host.group(host.pNetwork, host.getString(R.string.system_exit_node)));
			}
			host.note(host.pNetwork, host.getString(host.pageAvailability == PageAvailability.LOADING
					? R.string.loading : R.string.network_unavailable));
			return;
		}
		LinearLayout exitNode = host.group(host.pNetwork, host.getString(R.string.system_exit_node));
		View exit = host.action(exitNode, R.drawable.ic_globe, host.getString(R.string.network_choose_exit),
				exitNodeLabel(st.optJSONObject("network")), v -> chooseExitNode());
		host.bind(MainActivity.TAB_NETWORK, st, snapshot -> {
			JSONObject network = snapshot.optJSONObject("network");
			updateAction(exit, snapshot, exitNodeLabel(network));
		});
		host.addToggle(MainActivity.TAB_NETWORK, exitNode, R.drawable.ic_wifi, "exit-node-allow-lan-access", host.getString(R.string.network_exit_lan),
				host.getString(R.string.network_exit_lan_sub), st);
		addBypassRules(exitNode);
		host.addToggle(MainActivity.TAB_NETWORK, exitNode, R.drawable.ic_globe, "advertise-exit-node", host.getString(R.string.network_advertise_exit),
				host.getString(R.string.network_advertise_exit_sub), st);

		LinearLayout routing = host.group(host.pNetwork, host.getString(R.string.network_subnet_routes));
		host.addToggle(MainActivity.TAB_NETWORK, routing, R.drawable.ic_route, "accept-routes", host.getString(R.string.t_accept_routes),
				host.getString(R.string.t_accept_routes_sub), st);
		View subnets = host.action(routing, R.drawable.ic_globe, host.getString(R.string.network_advertise_routes),
				host.getString(R.string.network_no_routes), v -> editSubnetRoutes());
		host.bind(MainActivity.TAB_NETWORK, st, snapshot -> {
			JSONObject network = snapshot.optJSONObject("network");
			String routes = advertisedRoutes(network);
			updateAction(subnets, snapshot, routes.isEmpty() ? host.getString(R.string.network_no_routes) : routes);
		});
		TextView notice = host.note(host.pNetwork, "");
		host.bind(MainActivity.TAB_NETWORK, st, snapshot -> MainActivity.setText(notice, host.getString(MainActivity.daemonUp(snapshot)
				&& snapshot.optJSONObject("network") != null ? R.string.network_approval : R.string.network_unavailable)));

		LinearLayout security = host.group(host.pNetwork, host.getString(R.string.network_dns_security));
		host.addToggle(MainActivity.TAB_NETWORK, security, R.drawable.ic_globe, "accept-dns", host.getString(R.string.network_accept_dns),
				host.getString(R.string.network_accept_dns_sub), st);
		host.addToggle(MainActivity.TAB_NETWORK, security, R.drawable.ic_shield, "shields-up", host.getString(R.string.t_shields_up),
				host.getString(R.string.t_shields_up_sub), st);
		host.addToggle(MainActivity.TAB_NETWORK, security, R.drawable.ic_globe, "run-webclient", host.getString(R.string.t_webclient),
				host.getString(R.string.t_webclient_sub), st, "webclient");
	}

	private void updateAction(View row, JSONObject st, String value) {
		int reason = MainActivity.unavailableReason(st, MainActivity.TAB_NETWORK, null);
		MainActivity.setSubtitle(row, reason == 0 ? value : host.getString(reason));
		host.setActionAvailable(row, reason == 0);
	}

	private static String advertisedRoutes(JSONObject network) {
		JSONArray routes = network == null ? null : network.optJSONArray("advertiseRoutes");
		List<String> values = new ArrayList<>();
		if (routes != null) {
			for (int i = 0; i < routes.length(); i++) {
				String route = routes.optString(i, "");
				if (!route.isEmpty()) values.add(route);
			}
		}
		return android.text.TextUtils.join(", ", values);
	}

	private String exitPeerLabel(JSONObject peer) {
		String id = peer.optString("id");
		String hostname = peer.optString("host", id);
		String ip = peer.optString("ip");
		return (hostname.isEmpty() ? id : hostname) + (ip.isEmpty() ? "" : " · " + ip)
				+ (peer.optBoolean("online") ? "" : " · " + host.getString(R.string.peer_offline));
	}

	private String exitNodeLabel(JSONObject network) {
		if (network == null) return host.getString(R.string.network_unavailable);
		String id = network.optString("exitNodeID");
		String ip = network.optString("exitNodeIP");
		String automatic = network.optString("autoExitNode");
		if (!automatic.isEmpty()) return host.getString(R.string.network_exit_auto, automatic);
		JSONObject peer = findExitPeer(network, id, ip);
		if (peer != null) return exitPeerLabel(peer);
		String configured = id.isEmpty() ? ip : id;
		return configured.isEmpty() ? host.getString(R.string.network_no_exit)
				: host.getString(R.string.network_exit_unavailable, configured);
	}

	private static JSONObject findExitPeer(JSONObject network, String id, String ip) {
		JSONArray nodes = network == null ? null : network.optJSONArray("exitNodes");
		if (nodes == null || (id.isEmpty() && ip.isEmpty())) return null;
		for (int i = 0; i < nodes.length(); i++) {
			JSONObject p = nodes.optJSONObject(i);
			if (matchesExit(p, id, ip)) return p;
		}
		return null;
	}

	private static boolean matchesExit(JSONObject peer, String id, String ip) {
		return peer != null && ((!id.isEmpty() && id.equals(peer.optString("id")))
				|| (!ip.isEmpty() && (ip.equals(peer.optString("ip")) || ip.equals(peer.optString("ipv6")))));
	}

	String systemExitLabel(JSONObject snapshot) {
		JSONObject network = snapshot.optJSONObject("network");
		JSONObject exit = snapshot.optJSONObject("exitNode");
		if (exit == null) {
			if (network == null) return "";
			String automatic = network.optString("autoExitNode");
			if (!automatic.isEmpty()) return host.getString(R.string.network_exit_auto, automatic);
		}
		String id = exit == null ? network.optString("exitNodeID") : exit.optString("id");
		String ip = exit == null ? network.optString("exitNodeIP") : exit.optString("ip");
		JSONObject peer = findExitPeer(network, id, ip);
		String hostname = peer == null ? "" : peer.optString("host");
		if (ip.isEmpty() && peer != null) ip = peer.optString("ip");
		if (hostname.isEmpty()) return ip.isEmpty() ? id : ip;
		return ip.isEmpty() ? hostname : hostname + " · " + ip;
	}

	private void chooseExitNode() {
		if (host.controlMutation.active() || host.status == null) return;
		String account = host.account(), session = host.session();
		if (account.isEmpty() || session.isEmpty()) return;
		JSONObject network = host.status.optJSONObject("network");
		if (network == null) return;
		String id = network.optString("exitNodeID");
		String ip = network.optString("exitNodeIP");
		boolean automatic = !network.optString("autoExitNode").isEmpty();
		List<String> ids = new ArrayList<>();
		List<String> labels = new ArrayList<>();
		ids.add("");
		labels.add(host.getString(R.string.network_no_exit));
		int selected = id.isEmpty() && ip.isEmpty() && !automatic ? 0 : -1;
		JSONArray nodes = network.optJSONArray("exitNodes");
		if (nodes != null) {
			for (int i = 0; i < nodes.length(); i++) {
				JSONObject p = nodes.optJSONObject(i);
				if (p == null || p.optString("id").isEmpty()) continue;
				if (!automatic && matchesExit(p, id, ip)) selected = ids.size();
				ids.add(p.optString("id"));
				labels.add(exitPeerLabel(p));
			}
		}
		final int current = selected;
		Sheet.choice(host, host.getString(R.string.network_choose_exit), labels.toArray(new String[0]), selected, which -> {
			if (which != current && !host.isFinishing() && !host.isDestroyed())
				host.applyPref("exit-node", ids.get(which), host.getString(R.string.network_choose_exit), account, session);
		});
	}

	private void editSubnetRoutes() {
		if (host.controlMutation.active() || host.status == null) return;
		String account = host.account(), session = host.session();
		if (account.isEmpty() || session.isEmpty()) return;
		JSONObject network = host.status.optJSONObject("network");
		if (network == null) return;
		android.widget.EditText input = new android.widget.EditText(host);
		input.setTextColor(Theme.text);
		input.setHintTextColor(Theme.hint);
		input.setTextSize(15f);
		input.setPadding(host.dp(14), host.dp(9), host.dp(14), host.dp(9));
		input.setBackground(Ui.fieldBg(host));
		input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
				| android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
		input.setSingleLine(true);
		input.setHint("192.168.1.0/24, 10.0.0.0/8");
		input.setContentDescription(host.getString(R.string.network_advertise_routes));
		input.setText(advertisedRoutes(network));
		Sheet.card(host).title(host.getString(R.string.network_advertise_routes))
				.subtitle(host.getString(R.string.network_routes_help))
				.add(input).primary(host.getString(R.string.bypass_save), () ->
						host.applyPref("advertise-routes", input.getText().toString().trim(),
								host.getString(R.string.network_advertise_routes), account, session))
				.secondary(host.getString(android.R.string.cancel)).show();
	}
}
