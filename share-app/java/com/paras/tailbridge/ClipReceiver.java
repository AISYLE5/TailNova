// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.*;
import android.content.*;
import android.os.PersistableBundle;
import android.security.keystore.KeyProperties;
import android.security.keystore.KeyProtection;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyStore;
import java.util.Base64;
import javax.crypto.SecretKey;
import javax.crypto.spec.SecretKeySpec;

public final class ClipReceiver extends BroadcastReceiver {
	private static final String PREFIX = "tailbridge.clip2.";
	private static final String CHANNEL = "clipboard";
	private static final String SLOT = "/data/adb/tailscale/run/clip2.pending";

	private static KeyStore store() throws Exception {
		KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
		ks.load(null);
		return ks;
	}

	static void pair(Context c, String local, String peer, String code) throws Exception {
		byte[] raw = Base64.getUrlDecoder().decode(code);
		if (raw.length != 32 || !Base64.getUrlEncoder().withoutPadding().encodeToString(raw).equals(code))
			throw new IllegalArgumentException();
		KeyProtection protection = new KeyProtection.Builder(
				KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
				.setBlockModes(KeyProperties.BLOCK_MODE_GCM)
				.setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build();
		store().setEntry(PREFIX + peer, new KeyStore.SecretKeyEntry(
				new SecretKeySpec(raw, "AES")), protection);
		c.getSharedPreferences(CHANNEL, 0).edit().putString(peer, local).apply();
	}

	static void forget(Context c, String peer) throws Exception {
		store().deleteEntry(PREFIX + peer);
		c.getSharedPreferences(CHANNEL, 0).edit().remove(peer).apply();
	}

	static boolean paired(Context c, String local, String peer) {
		return !local.isEmpty() && local.equals(c.getSharedPreferences(CHANNEL, 0).getString(peer, ""));
	}

	static void send(Context c, String local, String peer, String text) throws Exception {
		if (!paired(c, local, peer)) throw new IllegalStateException();
		SecretKey key = (SecretKey) store().getKey(PREFIX + peer, null);
		String wire = ClipWire.encode(key, local, peer, text);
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
		if (prefs.getAll().isEmpty()) return 73;
		// The root daemon owns this fixed slot. Never take a path from an Intent.
		String raw = readSlot();
		if (raw.isEmpty()) return 0;
		ClipWire wire;
		try {
			wire = new ClipWire(raw);
		} catch (IllegalArgumentException malformed) {
			return 73;
		}
		String local = prefs.getString(wire.sender, "");
		if (!wire.recipient.equals(local)) return 73;
		long last = prefs.getLong("last", 0);
		long now = System.currentTimeMillis();
		SecretKey key = (SecretKey) store().getKey(PREFIX + wire.sender, null);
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
