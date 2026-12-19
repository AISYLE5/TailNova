// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.os.SystemClock;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.concurrent.*;
import org.json.JSONObject;

/** One explicitly paired profile. No v2 fallback after activation. */
final class ClipSession {
	private static final File DIR = new File("/data/adb/tailscale/tbclip3");
	private static final File PEER = new File(DIR, "peer");
	private static final String ENGINE = "/data/adb/tailscale/bin/tbclip3";
	private static final ThreadPoolExecutor replies = new ThreadPoolExecutor(1, 1, 0,
			TimeUnit.SECONDS, new ArrayBlockingQueue<>(16));
	private static final ConcurrentHashMap<String, CompletableFuture<String>> waiting = new ConcurrentHashMap<>();
	private static Process child;
	private static BufferedReader input;
	private static boolean paired;
	private static long lastSend;

	static synchronized boolean enabled() {
		if (PEER.exists()) paired = true;
		return paired;
	}

	private static synchronized String command(String route, String request) throws Exception {
		if (child == null || !child.isAlive()) {
			child = new ProcessBuilder(ENGINE, "serve", DIR.getPath())
					.redirectError(new File("/dev/null")).start();
			input = new BufferedReader(new InputStreamReader(child.getInputStream(), StandardCharsets.US_ASCII));
		}
		Process proc = child;
		BufferedReader reader = input;
		FutureTask<String> io = new FutureTask<>(() -> {
			OutputStream out = proc.getOutputStream();
			out.write((route + " " + request + "\n").getBytes(StandardCharsets.US_ASCII));
			out.flush();
			return reader.readLine();
		});
		new Thread(io, "tbclip3-pipe").start();
		try {
			String response = io.get(3, TimeUnit.SECONDS);
			if (response == null) throw new EOFException();
			return response;
		} catch (Exception failure) {
			proc.destroyForcibly();
			child = null;
			throw failure;
		}
	}

	private static String route(JSONObject status, String target) throws Exception {
		JSONObject self = status.getJSONObject("Self");
		String owner = self.getLong("UserID") + ":";
		String result = owner + self.getString("ID") + " " + owner + target;
		if (!result.matches("[0-9]+:[A-Za-z0-9_-]{1,96} [0-9]+:[A-Za-z0-9_-]{1,96}"))
			throw new IOException();
		return result;
	}

	private static void transfer(String ip, String response) throws Exception {
		if (!response.startsWith("WIRE TBCLIP3|")) throw new IOException();
		ClipDaemon.run(SystemClock.elapsedRealtime() + 6500, response.substring(5), 4096,
				"file", "cp", "--name", "TBCLIP3-" + ClipWire.newId() + ".tbclip", "-", ip + ":");
	}

	static void send(JSONObject status, String target, String ip, String id, String text) throws Exception {
		String route = route(status, target);
		CompletableFuture<String> ready = new CompletableFuture<>();
		waiting.put(id, ready);
		try {
			// The peer may have retired its idle worker. Only the serial
			// outbound queue advances this clock, never inbound traffic.
			long now = SystemClock.elapsedRealtime();
			if (now - lastSend >= 60000) command(route, "RESET " + id);
			lastSend = now;
			String start = command(route, "START " + id);
			if (!start.equals("READY " + id)) {
				transfer(ip, start);
				if (!ready.get(30, TimeUnit.SECONDS).equals("READY " + id)) throw new IOException();
				JSONObject fresh = ClipDaemon.status(SystemClock.elapsedRealtime() + 6500);
				if (!route.equals(route(fresh, target)) || !ip.equals(ClipDaemon.peerById(fresh, target)))
					throw new IOException();
			}
			CompletableFuture<String> ack = new CompletableFuture<>();
			waiting.put(id, ack);
			if (!SystemClipboard.ownerReady()) throw new IOException();
			transfer(ip, command(route, "DATA " + id + " " +
					Base64.getEncoder().encodeToString(text.getBytes(StandardCharsets.UTF_8))));
			String result = ack.get(30, TimeUnit.SECONDS);
			if (!result.equals("RESULT " + id + " WRITTEN")) throw new IOException();
		} catch (Exception failure) {
			command(route, "RESET " + id);
			throw failure;
		} finally {
			waiting.remove(id);
		}
	}

	static int receive(String raw, long deadline) throws Exception {
		if (raw.indexOf('\n') >= 0 || raw.indexOf('\r') >= 0 || !SystemClipboard.ownerReady()) return 72;
		if (raw.indexOf(' ') >= 0 || raw.indexOf(0) >= 0) return 72;
		String[] f = raw.split("\\|", 9);
		if (f.length != 9 || !f[6].matches("[0-9]+:[A-Za-z0-9_-]{1,96}")) return 72;
		if (!f[5].matches("[0-9]{13}") || Long.parseLong(f[5]) < System.currentTimeMillis() - 120000)
			return 72;
		String target = f[6].substring(f[6].indexOf(':') + 1);
		JSONObject status = ClipDaemon.status(deadline);
		String ip = ClipDaemon.peerById(status, target);
		String route = route(status, target);
		if (ip.isEmpty() || !route.equals(f[7] + " " + f[6])) return 72;
		String result = command(route, "IN " + raw);
		String[] parts = result.split(" ", 3);
		switch (parts[0]) {
		case "READY":
		case "RESULT":
			CompletableFuture<String> signal = waiting.get(parts[1]);
			if (signal != null) signal.complete(result);
			return 71;
		case "WRITE":
			String outcome = "REJECTED";
			try {
				String text = new String(Base64.getDecoder().decode(parts[2]), StandardCharsets.UTF_8);
				if (Long.parseLong(f[5]) < System.currentTimeMillis() - 120000) outcome = "EXPIRED";
				else {
					byte[] profile = java.nio.file.Files.readAllBytes(PEER.toPath());
					boolean written = SystemClipboard.write(text, Long.parseLong(f[5]), () -> {
						JSONObject fresh = ClipDaemon.status(SystemClock.elapsedRealtime() + 4000);
						return route.equals(route(fresh, target)) && ip.equals(ClipDaemon.peerById(fresh, target))
								&& java.util.Arrays.equals(profile, java.nio.file.Files.readAllBytes(PEER.toPath()));
					});
					outcome = written ? "UNVERIFIED" : "EXPIRED";
				}
			} catch (Exception ignored) { /* keep rejection */ }
			result = command(route, "ACK " + parts[1] + " " + outcome);
			break;
		case "WIRE": break;
		default: return 72;
		}
		String reply = result;
		replies.execute(() -> {
			try { transfer(ip, reply); } catch (Exception ignored) { /* unknown at sender */ }
		});
		return 71;
	}
}
