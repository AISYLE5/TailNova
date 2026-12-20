// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.paras.tailbridge;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/** Client for the module's tailscaled.api. Every call runs as root. */
final class Api {
	static final String ADB_WIRELESS_PORT = "5555";

	private static final String PATH = "/data/adb/tailscale/scripts/tailscaled.api";

	private Api() {}

	/** Root works, but the module could not be reached. Distinct from no root. */
	static final class ApiBroken extends Exception {
		ApiBroken(String msg) { super(msg); }
	}

	/**
	 * Root works and the module is installed, but a command ran past its
	 * budget. Its own kind on purpose: the UI must not tell the user their
	 * module is broken (or that root is missing) because a busy daemon was
	 * slow to answer, and a retry is safe because the command already
	 * finished or timed out on the other side.
	 */
	static final class Slow extends Exception {
		Slow(String msg) {
			super(msg);
		}
	}

	private static final long DEFAULT_TIMEOUT_MS = 30_000;

	private static JSONObject call(String... args) throws Exception {
		return call(DEFAULT_TIMEOUT_MS, args);
	}

	private static String callRaw(long timeoutMs, String... args) throws Exception {
		if ("status".equals(args[0])) return callRaw(Root::sh, timeoutMs, args);
		return callRaw(Root::once, timeoutMs, args);
	}

	@FunctionalInterface
	private interface RootCommand {
		String run(String command, long timeoutMs) throws Exception;
	}

	private static String callRaw(RootCommand root, long timeoutMs, String... args) throws Exception {
		StringBuilder cmd = new StringBuilder(PATH);
		for (String a : args) {
			cmd.append(" '").append(a.replace("'", "'\\''")).append('\'');
		}
		try {
			return root.run(cmd.toString(), timeoutMs).trim();
		} catch (Root.Denied d) {
			throw d;
		} catch (Root.Timeout t) {
			throw new Slow(t.getMessage());
		} catch (Exception e) {
			throw new ApiBroken("root is available but the module is not installed or "
					+ "is broken: " + e);
		}
	}

	private static JSONObject call(long timeoutMs, String... args) throws Exception {
		return parseObject(callRaw(timeoutMs, args));
	}

	static JSONObject parseObject(String out) throws Exception {
		int i = out.indexOf('{');
		if (i < 0) {
			// The command ran, so root works. Something else is wrong, and
			// saying "grant root permission" here sends the user to a setting
			// that cannot possibly fix it.
			String why = out.isEmpty() ? "(no output)" : out;
			if (why.length() > 200) {
				why = why.substring(0, 200) + "…";
			}
			throw new ApiBroken("the module is installed but not answering: " + why);
		}
		JSONObject o = new JSONObject(out.substring(i));
		if (!o.optBoolean("ok", false)) {
			throw new IllegalStateException(o.optString("error", "unknown error"));
		}
		return o;
	}

	static void setReceiveDir(String path) throws Exception {
		call("receive-dir", path);
	}

	static JSONObject bypass() throws Exception {
		return parseObject(callRaw(Root::shBypass, DEFAULT_TIMEOUT_MS, "bypass"));
	}

	static JSONObject saveBypass(String config, String expected) throws Exception {
		return parseObject(callRaw(Root::shBypass, DEFAULT_TIMEOUT_MS, "bypass", config, expected));
	}

	static final class Peer {
		final String id;
		final String name;
		final String ip;
		final String os;
		final boolean online;
		final String lastSeen, link, relay;

		boolean sameAs(Peer p) {
			return p != null && id.equals(p.id) && name.equals(p.name) && ip.equals(p.ip)
					&& os.equals(p.os) && online == p.online && lastSeen.equals(p.lastSeen)
					&& link.equals(p.link) && relay.equals(p.relay);
		}

		Peer(String id, String name, String ip, String os, boolean online,
				String lastSeen, String relay, String link) {
			this.id = id;
			this.name = name;
			this.ip = ip;
			this.os = os;
			this.online = online;
			this.lastSeen = lastSeen;
			this.relay = relay;
			this.link = link;
		}
	}

	static String statusDocument() throws Exception {
		return callRaw(DEFAULT_TIMEOUT_MS, "status");
	}

	static List<Peer> peersFrom(JSONObject st) {
		List<Peer> out = new ArrayList<>();
		JSONArray arr = st.optJSONArray("peers");
		if (arr == null) {
			return out;
		}
		for (int i = 0; i < arr.length(); i++) {
			JSONObject p = arr.optJSONObject(i);
			if (p == null) {
				continue;
			}
			JSONArray ips = p.optJSONArray("ips");
			String ip = ips != null && ips.length() > 0 ? ips.optString(0) : "";
			out.add(new Peer(
					p.isNull("id") ? "" : p.optString("id"),
					p.optString("host", ip.isEmpty() ? "peer" : ip),
					ip,
					p.optString("os", ""),
					p.optBoolean("online", false),
					p.optString("lastSeen", ""),
					p.optString("relay", ""), p.optString("link", "unknown")));
		}
		return out;
	}

	static Peer resolve(List<Peer> peers, String id) {
		if (!id.isEmpty()) {
			for (Peer p : peers)
				if (id.equals(p.id) && p.online && !p.ip.isEmpty()) return p;
		}
		throw new IllegalStateException("invalid peer: " + id);
	}

	/**
	 * The whole answer from the feed: current, latest, and whether they differ.
	 *
	 * <p>Tapping "check" needs all three. Asking only for the latest version
	 * cannot tell "you are up to date" from "we could not reach the feed",
	 * which is how the update row used to end up promising an install that had
	 * nothing to install.
	 */
	static JSONObject updateCheckInfo() throws Exception {
		return call("update-check");
	}

	/**
	 * Wireless debugging: adb over TCP, on the phone's Tailscale address.
	 *
	 * <p>The port is set twice: once as the property that survives a
	 * reboot, and once as the running one. adbd is then restarted, because
	 * it reads the port when it starts and nothing else makes it listen.
	 *
	 * <p>This needs no help from the module. It is a property and a
	 * restart, and the app already has root.
	 */
	static void adbWireless(boolean on) throws Exception {
		String cmd = on
				? "setprop persist.adb.tcp.port " + ADB_WIRELESS_PORT
						+ "; setprop service.adb.tcp.port " + ADB_WIRELESS_PORT
				: "setprop persist.adb.tcp.port ''; setprop service.adb.tcp.port ''";
		String out = Root.once(cmd + "; setprop ctl.restart adbd", 30_000);
		if (!out.isEmpty()) {
			throw new IllegalStateException(out);
		}
		// adbd needs a moment to come back up.
		try {
			Thread.sleep(2000);
		} catch (InterruptedException ignored) {
			Thread.currentThread().interrupt();
		}
	}

	/**
	 * Whether adbd is listening for TCP connections.
	 *
	 * <p>It comes out of the module's status, which the app asks for anyway.
	 * Reading it separately meant a second root call on every refresh, and
	 * a root call is a process, a pipe and the root manager.
	 */
	static boolean adbWirelessOn(JSONObject status) {
		if (status == null) {
			return false;
		}
		String p = status.optString("adbPort", "").trim();
		return !p.isEmpty();
	}

	// Match the core's transfer deadline and allow time for su startup.
	static long sendBudgetMs(long bytes) {
		long seconds = bytes > 40_000_000 ? Math.min(14_400, bytes / 100_000 + 300) : 300;
		return (seconds + 30) * 1000;
	}

	/** Apply a preference. Returns the refreshed status document. */
	static JSONObject set(String key, String value) throws Exception {
		return call("set", key, value);
	}

	/** start | stop | restart | status */
	static JSONObject service(String action) throws Exception {
		return call(120_000, "service", action);
	}

	/**
	 * Download, install and health-check a new daemon, rolling back on failure.
	 *
	 * <p>Genuinely slow: a binary download, a daemon restart and a settle
	 * window. It gets its own budget so the short read timeout does not kill it
	 * halfway and leave the module in an unknown state.
	 */
	static JSONObject update() throws Exception {
		return call(600_000, "update");
	}

	/** Restore the previous daemon. Also restarts and health-checks. */
	static JSONObject rollback() throws Exception {
		return call(150_000, "rollback");
	}

	static String logs(int lines) throws Exception {
		JSONObject o = call("logs", String.valueOf(lines));
		return o.optString("log", "");
	}

	static JSONObject login() throws Exception {
		return call("login");
	}

	static JSONObject logout() throws Exception {
		return call("logout");
	}

}
