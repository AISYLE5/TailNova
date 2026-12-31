// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/** Client for the native guard. Every call runs as root. */
final class Api {
	static final String ADB_WIRELESS_PORT = "5555";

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
		try {
			return Root.request(timeoutMs, args);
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
		return parseObject(callRaw(timeoutMs, args), false);
	}

	private static JSONObject parseObject(String out, boolean status) throws Exception {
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
		if ((status || o.has("bridge")) && !validStatusProtocol(o.opt("bridge"), o.opt("abi"), o.opt("protocol")))
			throw new ApiBroken("incompatible TailNova core");
		return o;
	}

	static JSONObject parseStatus(String out) throws Exception {
		return parseObject(out, true);
	}

	static boolean validStatusProtocol(Object bridge, Object abi, Object protocol) {
		return bridge instanceof Boolean && "TailNova-ABI-1".equals(abi) && Integer.valueOf(1).equals(protocol);
	}

	static boolean supportsNetworkCapability(JSONObject status, String capability) {
		if (capability == null) return true;
		JSONObject capabilities = status == null ? null : status.optJSONObject("networkCapabilities");
		return capabilities != null && Boolean.TRUE.equals(capabilities.opt(capability));
	}

	static String receiveDir() throws Exception {
		return call("receive-dir").getString("receiveDir");
	}

	static String setReceiveDir(String path) throws Exception {
		return call("receive-dir", path).getString("receiveDir");
	}

	static JSONObject bypass() throws Exception {
		return call("bypass");
	}

	static JSONObject bypassInterfaces() throws Exception {
		return call("bypass", "interfaces");
	}

	static JSONObject saveBypass(String config, String expected, String scope, String session) throws Exception {
		return call("bypass", config, expected, scope, session);
	}

	static final class Peer {
		final String id, key, name, ip, os;
		final boolean online, file, text;
		final String lastSeen;

		boolean sameAs(Peer p) {
			return p != null && id.equals(p.id) && key.equals(p.key) && name.equals(p.name) && ip.equals(p.ip)
					&& os.equals(p.os) && online == p.online && file == p.file && text == p.text
					&& lastSeen.equals(p.lastSeen);
		}

		Peer(String id, String key, String name, String ip, String os, boolean online,
				boolean file, boolean text, String lastSeen) {
			this.id = id;
			this.key = ClipRequest.validKey(key) && key.endsWith(":" + id) ? key : "";
			this.name = name;
			this.ip = ip;
			this.os = os;
			this.online = online;
			this.file = file && online && !this.key.isEmpty();
			this.text = text && online && !this.key.isEmpty();
			this.lastSeen = lastSeen;
		}
	}

	static JSONObject status() throws Exception { return parseStatus(statusDocument()); }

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
					p.isNull("id") ? "" : p.optString("id"), p.optString("key"),
					p.optString("host", ip.isEmpty() ? "peer" : ip),
					ip,
					p.optString("os", ""),
					p.optBoolean("online", false), p.optBoolean("file"), p.optBoolean("text"),
					p.optString("lastSeen", "")));
		}
		return out;
	}

	/** Shared UI/send lookup: ambiguous or invalid identities are not selectable. */
	static java.util.Map<String, Peer> peerIndex(List<Peer> peers) {
		java.util.Map<String, Peer> index = new java.util.HashMap<>();
		for (Peer p : peers)
			if (!p.key.isEmpty()) index.put(p.key, index.containsKey(p.key) ? null : p);
		index.values().removeIf(java.util.Objects::isNull);
		return index;
	}

	static void adbWireless(boolean on) throws Exception {
		call("adb", on ? ADB_WIRELESS_PORT : "");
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

	// The core enforces idle timeouts. Give it time to return the final result.
	static final long SEND_LIMIT_MS = 86_430_000L;

	/** Apply a preference. Returns the refreshed status document. */
	static JSONObject set(String key, String value, String account, String session) throws Exception {
		if (!ClipRequest.validKey(account) || !ClipRequest.validSession(session)) throw new IllegalArgumentException("invalid account or session");
		return parseStatus(callRaw(DEFAULT_TIMEOUT_MS, "set", key, value, account, session));
	}

	/** start | stop | restart | status */
	static JSONObject service(String action) throws Exception {
		return parseStatus(callRaw(120_000, "service", action));
	}

	/**
	 * Download, install and start a new daemon, rolling back on startup failure.
	 *
	 * <p>Genuinely slow: a binary download, a daemon restart and a settle
	 * window. It gets its own budget so the short read timeout does not kill it
	 * halfway and leave the module in an unknown state.
	 */
	static JSONObject update(String version) throws Exception {
		return version == null ? call("update-check") : call(600_000, "update", version);
	}

	static JSONObject login() throws Exception {
		return call("login");
	}

	static JSONObject logout(String account, String session) throws Exception {
		if (!ClipRequest.validKey(account) || !ClipRequest.validSession(session)) throw new IllegalArgumentException("invalid account or session");
		return parseStatus(callRaw(DEFAULT_TIMEOUT_MS, "logout", account, session));
	}

}
