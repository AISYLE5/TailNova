// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.*;
import android.content.*;
import android.os.PersistableBundle;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.TimeUnit;
import org.json.JSONObject;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import javax.crypto.spec.SecretKeySpec;

public final class ClipReceiver extends BroadcastReceiver {
	private static final String CHANNEL = "clipboard";
	private static final String SLOT = "/data/adb/tailscale/run/clip2.pending";

	// Keys live only for a single exchange. A file in Downloads cannot choose
	// the key that the receiver will accept for a clipboard write.
	private static final ConcurrentHashMap<String, CompletableFuture<ClipWire>> waiting = new ConcurrentHashMap<>();
	private static final class Pending {
		final ClipWire request;
		final byte[] key = new byte[32];
		final String node;
		Pending(ClipWire wire, String node) {
			this.node = node;
			request = wire;
			new java.security.SecureRandom().nextBytes(key);
		}
	}
	private static final java.util.Map<String, Pending> issued = new java.util.HashMap<>();

	// A restart invalidates all issued keys, so replay state has the same lifetime.
	private static final ClipWire.History history = new ClipWire.History();
	private static final java.util.concurrent.locks.ReentrantLock processing =
			new java.util.concurrent.locks.ReentrantLock();

	static void send(Context c, String local, Api.Peer pc, String text) throws Exception {
		String peer = pc.ip;
		String id = ClipWire.newId();
		java.security.KeyPair pair = ClipWire.ephemeral();
		CompletableFuture<ClipWire> future = new CompletableFuture<>();
		waiting.put(id, future);
		try {
			transfer(c, peer, ClipWire.request(id, local, peer, pair));
			ClipWire reply = future.get(30, TimeUnit.SECONDS);
			if (!reply.sender.equals(peer) || !reply.recipient.equals(local)) throw new IllegalArgumentException();
			if (!peer.equals(Api.resolve(Api.status(), pc.id).ip)) throw new IllegalStateException();
			transfer(c, peer, ClipWire.encode(new SecretKeySpec(reply.unwrap(pair), "AES"),
					local, peer, text, reply.dataId));
		} finally {
			waiting.remove(id);
		}
	}

	private static void transfer(Context c, String peer, String wire) throws Exception {
		File f = new File(c.getCacheDir(), "TBCLIP2-" + wire.substring(8, 40) + ".tbclip");
		try {
			Files.write(f.toPath(), wire.getBytes(StandardCharsets.US_ASCII));
			Api.send(peer, f.getAbsolutePath());
		} finally {
			Files.deleteIfExists(f.toPath());
		}
	}

	@Override public void onReceive(Context c, Intent intent) {
		if (!"com.paras.tailbridge.CLIP2".equals(intent.getAction())) return;
		long deadline = android.os.SystemClock.elapsedRealtime() + 7000;
		PendingResult result = goAsync();
		// Also bound synchronous process startup and Binder calls. A late worker
		// must never finish the same broadcast twice or acknowledge a retry.
		android.os.Handler handler = new android.os.Handler(android.os.Looper.getMainLooper());
		java.util.concurrent.atomic.AtomicBoolean finished = new java.util.concurrent.atomic.AtomicBoolean();
		Runnable expire = () -> {
			if (finished.compareAndSet(false, true)) result.finish();
		};
		handler.postDelayed(expire, 7500);
		new Thread(() -> {
			int code = 0;
			try {
				if (!processing.tryLock()) return;
				try {
					code = receive(c, deadline);
				} finally {
					processing.unlock();
				}
			} catch (Exception ignored) {
				// Never log payloads or throwables from the text decoder.
			} finally {
				handler.removeCallbacks(expire);
				if (finished.compareAndSet(false, true)) {
					result.setResultCode(code);
					result.finish();
				}
			}
		}).start();
	}

	// Never wait for Root.sh's shared lock. All commands share one foreground
	// broadcast budget, including su startup and reading the output pipe.
	private static final String CLI = "/data/adb/tailscale/bin/tailscale";
	private static String run(long deadline, String cmd, String input, int limit) throws Exception {
		long left = deadline - android.os.SystemClock.elapsedRealtime();
		if (left < 250) throw new java.util.concurrent.TimeoutException();
		Process process = new ProcessBuilder("/system/bin/su", "-c",
				"timeout " + Math.min(4, Math.max(1, left / 1000)) + " " + cmd + " 2>/dev/null").start();
		java.util.concurrent.FutureTask<String> task = new java.util.concurrent.FutureTask<>(() -> {
			try (java.io.OutputStream stdin = process.getOutputStream()) {
				stdin.write(input.getBytes(StandardCharsets.US_ASCII));
			}
			try (java.io.InputStream in = process.getInputStream()) {
				java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
				byte[] buf = new byte[8192];
				int n;
				while ((n = in.read(buf)) > 0) {
					if (out.size() + n > limit) throw new java.io.IOException();
					out.write(buf, 0, n);
				}
				if (process.waitFor() != 0) throw new java.io.IOException();
				return out.toString("UTF-8");
			}
		});
		new Thread(task).start();
		try {
			return task.get(deadline - android.os.SystemClock.elapsedRealtime(), TimeUnit.MILLISECONDS);
		} finally {
			process.destroy();
			task.cancel(true);
		}
	}

	private static boolean hasIp(JSONObject node, String ip) {
		org.json.JSONArray ips = node.optJSONArray("TailscaleIPs");
		for (int i = 0; ips != null && i < ips.length(); i++)
			if (ip.equals(ips.optString(i))) return true;
		return false;
	}

	private static String windowsPeer(long deadline, ClipWire wire) throws Exception {
		JSONObject status = new JSONObject(run(deadline, CLI + " status --json", "", 4194304));
		JSONObject self = status.getJSONObject("Self");
		JSONObject peers = status.getJSONObject("Peer");
		long owner = self.optLong("UserID");
		if (owner <= 0 || !hasIp(self, wire.recipient)) return "";
		for (java.util.Iterator<String> it = peers.keys(); it.hasNext();) {
			JSONObject peer = peers.getJSONObject(it.next());
			if (peer.optBoolean("Online") && owner == peer.optLong("UserID")
					&& "windows".equalsIgnoreCase(peer.optString("OS")) && hasIp(peer, wire.sender)
					&& !peer.isNull("ID")) return peer.optString("ID");
		}
		return "";
	}

	// 71 = consumed, 72 = duplicate/expired, 73 = rejected. No result means retry.
	private static int receive(Context c, long deadline) throws Exception {
		String raw = run(deadline, "head -c 350001 " + SLOT, "", 350001);
		if (raw.isEmpty() || android.os.SystemClock.elapsedRealtime() >= deadline) return 0;
		ClipWire wire;
		try {
			wire = new ClipWire(raw);
		} catch (IllegalArgumentException malformed) {
			return 73;
		}
		long now = System.currentTimeMillis();
		if (!wire.fresh(0, now)) return 72;
		if (wire.dataId != null) {
			CompletableFuture<ClipWire> future = waiting.get(wire.id);
			if (future != null) future.complete(wire);
			return 71;
		}
		issued.values().removeIf(reply -> !reply.request.fresh(0, now));
		String local = wire.recipient;
		if (wire.control != null) {
			if (c.getSystemService(KeyguardManager.class).isDeviceLocked()) return 0;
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
			run(deadline, CLI + " file cp --name TBCLIP2-" + wire.id + ".tbclip - "
					+ wire.sender + ":", response, 4096);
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
		if (c.getSystemService(KeyguardManager.class).isDeviceLocked()) return 0;
		if (android.os.SystemClock.elapsedRealtime() >= deadline) return 0;
		ClipData clip = ClipData.newPlainText("TailBridge", text);
		PersistableBundle flags = new PersistableBundle();
		flags.putBoolean("android.content.extra.IS_SENSITIVE", true);
		clip.getDescription().setExtras(flags);
		c.getSystemService(ClipboardManager.class).setPrimaryClip(clip);
		issued.remove(wire.id);
		history.delivered(pending.node, wire.time);
		try {
			NotificationManager nm = c.getSystemService(NotificationManager.class);
			nm.createNotificationChannel(new NotificationChannel(CHANNEL,
					c.getString(R.string.clip_title), NotificationManager.IMPORTANCE_DEFAULT));
			nm.notify(712, new Notification.Builder(c, CHANNEL)
					.setSmallIcon(R.drawable.ic_copy).setContentTitle("TailBridge")
					.setContentText(c.getString(R.string.clip_received, wire.sender))
					.setAutoCancel(true).build());
		} catch (RuntimeException ignored) {
			// Denied notification permission must not replay a delivered clip.
		}
		return 71;
	}
}
