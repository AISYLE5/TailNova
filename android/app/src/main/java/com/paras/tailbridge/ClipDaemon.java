// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.os.SystemClock;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.KeyPair;
import java.security.SecureRandom;
import java.util.*;
import java.util.concurrent.*;
import javax.crypto.spec.SecretKeySpec;
import org.json.JSONArray;
import org.json.JSONObject;

/** Dispatches both versions and owns TBCLIP2 state in the module process, never in the UI process. */
final class ClipDaemon {
	private static final String CLI = "/data/adb/tailscale/bin/tailscale";
	private static final class Outbound {
		final String local, peer;
		final CompletableFuture<ClipWire> future = new CompletableFuture<>();
		Outbound(String local, String peer) { this.local = local; this.peer = peer; }
	}
	private static final Map<String, Outbound> waiting = new ConcurrentHashMap<>();
	private static final class Pending {
		final ClipWire request;
		final byte[] key = new byte[32];
		final String node;
		Pending(ClipWire wire, String node) {
			this.node = node;
			request = wire;
			new SecureRandom().nextBytes(key);
		}
	}
	// Guarded by the receive monitor, including compatibility IPC.
	private static final Map<String, Pending> issued = new HashMap<>();
	private static final ClipWire.History history = new ClipWire.History();

	static int send(Set<String> targets, String text) {
		int sent = 0;
		for (String target : targets) {
			try {
				sendOne(target, text);
				sent++;
			} catch (InterruptedException stopped) {
				Thread.currentThread().interrupt();
				break;
			} catch (Exception ignored) {
				// Count per-peer failures without logging identifiers or clipboard data.
			}
		}
		return sent;
	}

	private static void sendOne(String target, String text) throws Exception {
		long deadline = SystemClock.elapsedRealtime() + 6500;
		JSONObject status = status(deadline);
		String local = ipv4(status.getJSONObject("Self"));
		String peer = peerById(status, target);
		if (local.isEmpty() || peer.isEmpty()) throw new IOException();
		String id = ClipWire.newId();
		if (ClipSession.enabled()) {
			ClipSession.send(status, target, peer, id, text);
			return;
		}
		KeyPair pair = ClipWire.ephemeral();
		Outbound exchange = new Outbound(local, peer);
		waiting.put(id, exchange);
		try {
			transfer(deadline, peer, ClipWire.request(id, local, peer, pair));
			ClipWire reply = exchange.future.get(30, TimeUnit.SECONDS);
			deadline = SystemClock.elapsedRealtime() + 6500;
			JSONObject fresh = status(deadline);
			if (!peer.equals(peerById(fresh, target)) || !local.equals(ipv4(fresh.getJSONObject("Self"))))
				throw new IOException();
			transfer(deadline, peer, ClipWire.encode(new SecretKeySpec(reply.unwrap(pair), "AES"),
					local, peer, text, reply.dataId));
		} finally {
			waiting.remove(id);
		}
	}

	private static String ipv4(JSONObject node) {
		JSONArray ips = node.optJSONArray("TailscaleIPs");
		for (int i = 0; ips != null && i < ips.length(); i++) {
			String ip = ips.optString(i);
			if (ip.matches("[0-9]{1,3}(\\.[0-9]{1,3}){3}")) return ip;
		}
		return "";
	}

	private static boolean hasIp(JSONObject node, String ip) {
		JSONArray ips = node.optJSONArray("TailscaleIPs");
		for (int i = 0; ips != null && i < ips.length(); i++)
			if (ip.equals(ips.optString(i))) return true;
		return false;
	}

	private static boolean eligible(long owner, JSONObject peer) {
		return owner > 0 && peer.optLong("UserID") == owner && peer.optBoolean("Online")
				&& "windows".equalsIgnoreCase(peer.optString("OS")) && !peer.isNull("ID");
	}

	static String peerById(JSONObject status, String id) throws Exception {
		long owner = status.getJSONObject("Self").optLong("UserID");
		JSONObject peers = status.getJSONObject("Peer");
		for (Iterator<String> it = peers.keys(); it.hasNext();) {
			JSONObject peer = peers.getJSONObject(it.next());
			if (eligible(owner, peer) && id.equals(peer.optString("ID"))) return ipv4(peer);
		}
		return "";
	}

	private static String windowsPeer(long deadline, ClipWire wire) throws Exception {
		JSONObject status = status(deadline);
		JSONObject self = status.getJSONObject("Self");
		if (!hasIp(self, wire.recipient)) return "";
		JSONObject peers = status.getJSONObject("Peer");
		long owner = self.optLong("UserID");
		for (Iterator<String> it = peers.keys(); it.hasNext();) {
			JSONObject peer = peers.getJSONObject(it.next());
			if (eligible(owner, peer) && hasIp(peer, wire.sender)) return peer.optString("ID");
		}
		return "";
	}

	static JSONObject status(long deadline) throws Exception {
		return new JSONObject(run(deadline, "", 4194304, "status", "--json"));
	}

	private static void transfer(long deadline, String peer, String wire) throws Exception {
		run(deadline, wire, 4096, "file", "cp", "--name",
				"TBCLIP2-" + wire.substring(8, 40) + ".tbclip", "-", peer + ":");
	}

	static String run(long deadline, String input, int limit, String... args) throws Exception {
		long left = deadline - SystemClock.elapsedRealtime();
		if (left < 250) throw new TimeoutException();
		List<String> command = new ArrayList<>(Arrays.asList("/system/bin/timeout",
				Long.toString(Math.min(4, Math.max(1, left / 1000))), CLI));
		command.addAll(Arrays.asList(args));
		Process process = new ProcessBuilder(command).redirectError(new File("/dev/null")).start();
		FutureTask<String> task = new FutureTask<>(() -> {
			try (OutputStream stdin = process.getOutputStream()) {
				stdin.write(input.getBytes(StandardCharsets.US_ASCII));
			}
			try (InputStream stdout = process.getInputStream()) {
				ByteArrayOutputStream out = new ByteArrayOutputStream();
				byte[] buf = new byte[8192];
				for (int n; (n = stdout.read(buf)) != -1;) {
					if (out.size() + n > limit) throw new IOException();
					out.write(buf, 0, n);
				}
				if (process.waitFor() != 0) throw new IOException();
				return out.toString("UTF-8");
			}
		});
		new Thread(task, "tailbridge-tailscale").start();
		try {
			return task.get(deadline - SystemClock.elapsedRealtime(), TimeUnit.MILLISECONDS);
		} finally {
			process.destroy();
			task.cancel(true);
		}
	}

	// 71 = consumed, 72 = duplicate/expired, 73 = rejected. No result means retry.
	static int receive(String raw, long deadline) throws Exception {
		return receive(raw, deadline, null);
	}

	static synchronized int receive(String raw, long deadline, String delivery) throws Exception {
		byte[] hash = java.security.MessageDigest.getInstance("SHA-256")
				.digest(raw.getBytes(StandardCharsets.US_ASCII));
		String digest = String.format(Locale.ROOT, "%064x", new java.math.BigInteger(1, hash));
		boolean repeatable = delivery != null && raw.startsWith("TBCLIP3|DATA|");
		String key = repeatable ? digest + delivery : digest;
		if (consumed.contains(key)) return 72;
		// A retransmission has a new Taildrop name. Pass it to the session
		// engine so it can return the previous ACK without a second write.
		int result = handle(raw, deadline);
		if (result == 71 || result == 72) {
			remember(key);
			if (repeatable) remember(digest); // fallback IPC has no filename
			// Bounded, root-only ciphertext receipts. A miss or concurrent update
			// falls back to the credential-checked IPC path.
			try (RandomAccessFile ring = new RandomAccessFile(
					"/data/adb/tailscale/run/clip.receipts", "rw")) {
				ring.seek(receiptSlot * 65L);
				ring.writeBytes(digest + "\n");
				receiptSlot = (receiptSlot + 1) % 256;
			} catch (IOException ignored) {}
		}
		return result;
	}

	private static int receiptSlot;
	private static final Set<String> consumed = new LinkedHashSet<>();

	private static void remember(String key) {
		if (consumed.size() >= 512) consumed.remove(consumed.iterator().next());
		consumed.add(key);
	}

	private static int handle(String raw, long deadline) throws Exception {
		if (raw.isEmpty() || android.os.SystemClock.elapsedRealtime() >= deadline) return 0;
		if (raw.startsWith("TBCLIP3|"))
			return ClipSession.enabled() ? ClipSession.receive(raw, deadline) : 72;
		if (raw.startsWith("TBCLIP2|") && ClipSession.enabled()) return 72;
		ClipWire wire;
		try {
			wire = new ClipWire(raw);
		} catch (IllegalArgumentException malformed) {
			return 73;
		}
		long now = System.currentTimeMillis();
		if (!wire.fresh(0, now)) return 72;
		if (wire.dataId != null) {
			Outbound reply = waiting.get(wire.id);
			if (reply != null && wire.sender.equals(reply.peer) && wire.recipient.equals(reply.local))
				reply.future.complete(wire);
			return 71;
		}
		issued.values().removeIf(reply -> !reply.request.fresh(0, now));
		String local = wire.recipient;
		if (wire.control != null) {
			if (!SystemClipboard.ownerReady()) return 72;
			String node = windowsPeer(deadline, wire);
			if (node.isEmpty()) return 73;
			for (Pending pending : issued.values()) {
				ClipWire reply = pending.request;
				if (wire.id.equals(reply.id)) return 72;
				if (wire.sender.equals(reply.sender) && now - reply.time < 1000) return 0;
			}
			if (issued.size() >= 64) return 0;
			Pending pending = new Pending(wire, node);
			String dataId = ClipWire.newId();
			String response;
			try {
				response = wire.reply(dataId, pending.key);
			} catch (java.security.GeneralSecurityException | IllegalArgumentException invalid) {
				return 73;
			}
			// ClipWire validates both the hexadecimal ID and numeric IPv4 fields.
			transfer(deadline, wire.sender, response);
			issued.put(dataId, pending);
			return 71;
		}
		Pending pending = issued.get(wire.id);
		if (pending == null || !pending.request.sender.equals(wire.sender)
				|| !local.equals(pending.request.recipient)) return 73;
		SecretKeySpec key = new SecretKeySpec(pending.key, "AES");
		String text;
		try {
			text = wire.open(key, local);
		} catch (java.security.GeneralSecurityException | IllegalArgumentException
				| java.nio.charset.CharacterCodingException invalid) {
			return 73;
		}
		if (!history.accepts(pending.node, wire, now)) {
			issued.remove(wire.id);
			return 72;
		}
		if (!SystemClipboard.ownerReady()) return 72;
		if (android.os.SystemClock.elapsedRealtime() >= deadline) return 0;
		if (!pending.node.equals(windowsPeer(deadline, wire))) return 72;
		String node = pending.node;
		String sender = wire.sender;
		boolean written = SystemClipboard.write(text, wire.time, () -> !ClipSession.enabled()
				&& sender.equals(peerById(status(SystemClock.elapsedRealtime() + 4000), node)));
		issued.remove(wire.id);
		if (!written) return 72;
		history.delivered(pending.node, wire.time);
		return 71;
	}
}
