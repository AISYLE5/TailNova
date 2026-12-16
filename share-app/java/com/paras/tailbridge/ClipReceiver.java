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
		Pending(ClipWire wire) {
			request = wire;
			new java.security.SecureRandom().nextBytes(key);
		}
	}
	private static final java.util.Map<String, Pending> issued = new java.util.HashMap<>();

	static boolean windowsPeer(JSONObject status, String local, String ip) {
		if (status == null || local.isEmpty()) return false;
		JSONObject self = status.optJSONObject("self");
		org.json.JSONArray ips = self == null ? null : self.optJSONArray("tailscaleIPs");
		for (int i = 0; ips != null && i < ips.length(); i++) {
			if (!local.equals(ips.optString(i))) continue;
			for (Api.Peer peer : Api.peersFrom(status))
				if (peer.online && "windows".equalsIgnoreCase(peer.os) && ip.equals(peer.ip)) return true;
		}
		return false;
	}

	static void send(Context c, String local, String peer, String text) throws Exception {
		String id = ClipWire.newId();
		java.security.KeyPair pair = ClipWire.ephemeral();
		CompletableFuture<ClipWire> future = new CompletableFuture<>();
		waiting.put(id, future);
		try {
			transfer(c, peer, ClipWire.request(id, local, peer, pair));
			ClipWire reply = future.get(30, TimeUnit.SECONDS);
			if (!reply.sender.equals(peer) || !reply.recipient.equals(local)) throw new IllegalArgumentException();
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
		PendingResult result = goAsync();
		new Thread(() -> {
			try {
				result.setResultCode(receive(c));
			} catch (Exception ignored) {
				// Never log payloads or throwables from the text decoder.
			} finally {
				result.finish();
			}
		}).start();
	}

	// Do not queue behind a long file transfer on the shared root shell.
	private static String readSlot() throws Exception {
		Process process = new ProcessBuilder("/system/bin/su", "-c", "head -c 350001 " + SLOT).start();
		java.util.concurrent.FutureTask<String> task = new java.util.concurrent.FutureTask<>(() -> {
			try (java.io.InputStream in = process.getInputStream()) {
				java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
				byte[] buf = new byte[8192];
				int n;
				while ((n = in.read(buf)) > 0 && out.size() <= 350000) out.write(buf, 0, n);
				return out.toString("US-ASCII");
			}
		});
		new Thread(task).start();
		try {
			return task.get(4, java.util.concurrent.TimeUnit.SECONDS);
		} finally {
			process.destroy();
		}
	}

	// 71 = consumed, 72 = duplicate/expired, 73 = rejected. No result means retry.
	private static synchronized int receive(Context c) throws Exception {
		SharedPreferences prefs = c.getSharedPreferences(CHANNEL, 0);
		// The root daemon owns this fixed slot. Never take a path from an Intent.
		String raw = readSlot();
		if (raw.isEmpty()) return 0;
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
			if (!windowsPeer(Api.status(), local, wire.sender)) return 73;
			for (Pending pending : issued.values()) {
				ClipWire reply = pending.request;
				if (wire.id.equals(reply.id)) return 72;
				if (wire.sender.equals(reply.sender) && now - reply.time < 1000) return 0;
			}
			if (issued.size() >= 64) return 0;
			Pending pending = new Pending(wire);
			String dataId = ClipWire.newId();
			String response;
			try {
				response = wire.reply(dataId, pending.key);
			} catch (java.security.GeneralSecurityException | IllegalArgumentException invalid) {
				return 73;
			}
			transfer(c, wire.sender, response);
			issued.put(dataId, pending);
			return 71;
		}
		Pending pending = issued.get(wire.id);
		if (pending == null || !pending.request.sender.equals(wire.sender)
				|| !local.equals(pending.request.recipient)) return 73;
		long last = prefs.getLong("last", 0);
		SecretKeySpec key = new SecretKeySpec(pending.key, "AES");
		String text;
		try {
			text = wire.open(key, local);
		} catch (java.security.GeneralSecurityException | IllegalArgumentException
				| java.nio.charset.CharacterCodingException invalid) {
			return 73;
		}
		if (!wire.fresh(last, now)) return 72;
		if (c.getSystemService(KeyguardManager.class).isDeviceLocked()) return 0;
		ClipData clip = ClipData.newPlainText("TailBridge", text);
		PersistableBundle flags = new PersistableBundle();
		flags.putBoolean("android.content.extra.IS_SENSITIVE", true);
		clip.getDescription().setExtras(flags);
		c.getSystemService(ClipboardManager.class).setPrimaryClip(clip);
		issued.remove(wire.id);
		prefs.edit().putLong("last", wire.time).commit();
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
