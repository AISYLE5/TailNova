// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.os.SystemClock;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructTimeval;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import org.json.JSONArray;
import org.json.JSONObject;

/** Root only. Both directions must traverse the local Tailscale TUN. */
final class ClipDaemon {
	private static final String CLI = "/data/adb/tailscale/bin/tailscale";
	private static final String TUN = "tailscale0";
	private static final int SO_BINDTODEVICE = 25; // Linux arm64
	private static final int TIMEOUT = 12000;
	private static InetAddress local;

	private static boolean tailIP(InetAddress addr) {
		byte[] ip = addr.getAddress();
		return ip.length == 4 && ip[0] == 100 && (ip[1] & 0xc0) == 0x40;
	}

	private static FileDescriptor open(int port) throws Exception {
		FileDescriptor fd = Os.socket(OsConstants.AF_INET, OsConstants.SOCK_STREAM | OsConstants.SOCK_CLOEXEC, 0);
		try {
			// Address binding alone doesn't constrain the ingress interface on Linux.
			Os.class.getMethod("setsockoptIfreq", FileDescriptor.class, int.class, int.class, String.class)
					.invoke(null, fd, OsConstants.SOL_SOCKET, SO_BINDTODEVICE, TUN);
			if (port != 0) Os.setsockoptInt(fd, OsConstants.SOL_SOCKET, OsConstants.SO_REUSEADDR, 1);
			Os.bind(fd, local, port);
			return fd;
		} catch (Exception failure) {
			Os.close(fd);
			throw failure;
		}
	}

	static void start() throws Exception {
		NetworkInterface tun = NetworkInterface.getByName(TUN);
		if (tun == null || !tun.isUp()) throw new IOException();
		for (InetAddress ip : Collections.list(tun.getInetAddresses())) {
			if (tailIP(ip)) { local = ip; break; }
		}
		if (local == null) throw new IOException();
		FileDescriptor listener = open(ClipHttp.PORT);
		Os.listen(listener, 8);
		try (FileWriter pid = new FileWriter("/data/adb/tailscale/run/clipboard.pid")) {
			pid.write(Os.getpid() + " " + local.getHostAddress() + " " + tun.getIndex() + "\n");
		}
		new Thread(() -> {
			for (;;) {
				FileDescriptor fd;
				try { fd = Os.accept(listener, null); }
				catch (Exception failed) { System.exit(2); return; }
				try {
					InetAddress source = ((InetSocketAddress) Os.getpeername(fd)).getAddress();
					if (!tailIP(source) || source.equals(local) || !SystemClipboard.ownerReady()) continue;
					long until = SystemClock.elapsedRealtime() + TIMEOUT;
					String ip = source.getHostAddress();
					Route route = resolve(null, ip);
					http(fd, until).receive(route.self, local.getHostAddress(), text -> {
						if (!route.matches(resolve(null, ip)) || SystemClock.elapsedRealtime() >= until) return false;
						return SystemClipboard.write(text,
								() -> route.matches(resolve(null, ip)));
					});
				} catch (Exception ignored) { /* No clipboard contents or identifiers in logs. */ }
				finally { try { Os.close(fd); } catch (Exception ignored) { } }
			}
		}, "tailbridge-incoming").start();
	}

	static int send(ClipRequest request) {
		try {
			if (!SystemClipboard.ownerReady()) return 0;
			Route route = resolve(request.target, null);
			FileDescriptor fd = open(0);
			try {
				ClipHttp http = http(fd, SystemClock.elapsedRealtime() + TIMEOUT);
				Os.connect(fd, InetAddress.getByName(route.ip), ClipHttp.PORT);
				http.send(route.peer, route.ip, request.text);
				return 1;
			} finally { Os.close(fd); }
		} catch (Exception rejected) { return 0; }
	}

	private static ClipHttp http(FileDescriptor fd, long until) throws Exception {
		StructTimeval timeout = StructTimeval.fromMillis(5000);
		Os.setsockoptTimeval(fd, OsConstants.SOL_SOCKET, OsConstants.SO_RCVTIMEO, timeout);
		Os.setsockoptTimeval(fd, OsConstants.SOL_SOCKET, OsConstants.SO_SNDTIMEO, timeout);
		// The caller owns the descriptor. Bound trickled input as well as idle sockets.
		InputStream input = new FileInputStream(fd) {
			@Override public int read(byte[] buffer, int offset, int size) throws IOException {
				if (SystemClock.elapsedRealtime() >= until) throw new SocketTimeoutException();
				return super.read(buffer, offset, size);
			}
		};
		return new ClipHttp(input, new FileOutputStream(fd));
	}

	private static final class Route {
		final String self, peer, ip;
		Route(String self, String peer, String ip) { this.self = self; this.peer = peer; this.ip = ip; }
		boolean matches(Route other) {
			return self.equals(other.self) && peer.equals(other.peer) && ip.equals(other.ip);
		}
	}

	private static boolean hasAddress(JSONObject node, String ip) {
		JSONArray ips = node.optJSONArray("TailscaleIPs");
		for (int i = 0; ips != null && i < ips.length(); i++)
			if (ip.equals(ips.optString(i))) return true;
		return false;
	}

	private static String ipv4(JSONObject node) throws Exception {
		JSONArray ips = node.optJSONArray("TailscaleIPs");
		for (int i = 0; ips != null && i < ips.length(); i++) {
			String ip = ips.optString(i);
			if (!ip.matches("100(\\.[0-9]{1,3}){3}")) continue;
			String[] octets = ip.split("\\.");
			byte[] raw = new byte[4];
			for (int j = 0; j < raw.length; j++) raw[j] = (byte) Integer.parseInt(octets[j]);
			InetAddress addr = InetAddress.getByAddress(raw);
			if (tailIP(addr) && addr.getHostAddress().equals(ip)) return ip;
		}
		return "";
	}

	private static boolean eligible(JSONObject node) {
		JSONArray tags = node.optJSONArray("Tags");
		return node.optBoolean("Online") && (tags == null || tags.length() == 0)
				&& !node.isNull("ID") && node.optString("ID").matches("[A-Za-z0-9_-]{1,96}");
	}

	// Authorize the actual socket address, never an identity supplied by the sender.
	private static Route resolve(String target, String source) throws Exception {
		JSONObject status = status();
		JSONObject self = status.getJSONObject("Self");
		long owner = self.getLong("UserID");
		if (!"Running".equals(status.optString("BackendState")) || owner <= 0 || !eligible(self)
				|| !local.getHostAddress().equals(ipv4(self))) throw new IOException();
		JSONObject peers = status.getJSONObject("Peer");
		Route result = null;
		for (Iterator<String> it = peers.keys(); it.hasNext();) {
			JSONObject node = peers.getJSONObject(it.next());
			if (target != null && !target.equals(node.optString("ID"))) continue;
			if (source != null && !hasAddress(node, source)) continue;
			String ip = ipv4(node);
			if (source != null && !source.equals(ip)) continue;
			if (result != null || ip.isEmpty() || ip.equals(local.getHostAddress()) || !eligible(node)
					|| owner != node.optLong("UserID") || !"windows".equalsIgnoreCase(node.optString("OS"))
					|| self.getString("ID").equals(node.getString("ID"))) throw new IOException();
			result = new Route(owner + ":" + self.getString("ID"), owner + ":" + node.getString("ID"), ip);
		}
		if (result == null) throw new IOException();
		return result;
	}

	private static JSONObject status() throws Exception {
		Process process = new ProcessBuilder("/system/bin/timeout", "4", CLI, "status", "--json")
				.redirectError(new File("/dev/null")).start();
		try (InputStream input = process.getInputStream()) {
			ByteArrayOutputStream out = new ByteArrayOutputStream();
			byte[] buffer = new byte[8192];
			for (int n; (n = input.read(buffer)) != -1;) {
				if (out.size() + n > 4194304) throw new IOException();
				out.write(buffer, 0, n);
			}
			if (process.waitFor() != 0) throw new IOException();
			return new JSONObject(out.toString("UTF-8"));
		} finally { process.destroy(); }
	}
}
