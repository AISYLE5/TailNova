// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.content.Context;
import android.os.Environment;

import java.io.File;

/**
 * The small amount of state shared by the app, its providers and the module.
 *
 * The document provider can read the configured folder before any activity starts.
 *
 * <p>The network core gets the same path through
 * {@code /data/adb/tailscale/taildrop.dir}, written when the folder changes.
 * Unconfigured installs use the same public Downloads subfolder in both layers.
 */
final class Store {

	private static final String PREFS = "tailnova";
	private static final String KEY_DIR = "receive_dir";
	private static final String KEY_URI = "receive_uri";
	private static final String KEY_EXPLICIT = "explicit_receive_dir";

	private Store() {}

	static File receiveDir(Context c) {
		String path = prefs(c).getString(KEY_DIR, "");
		return ReceiveFolders.resolve(defaultDir().getParentFile(), path, prefs(c).getBoolean(KEY_EXPLICIT, false));
	}

	private static boolean usesOldDefault(Context c, String path) {
		return !prefs(c).getBoolean(KEY_EXPLICIT, false)
				&& ReceiveFolders.wasOldDefault(defaultDir().getParentFile(), path);
	}

	// Older cores stored the same path for Reset and for a manually chosen
	// legacy folder. Only the latter has a corresponding app preference.
	static void restoreLegacyChoice(Context c, Runnable onChanged) {
		Context app = c.getApplicationContext();
		String path = prefs(app).getString(KEY_DIR, "");
		if (!usesOldDefault(app, path)) return;
		new Thread(() -> {
			try {
				boolean restored = Api.restoreChosenReceiveDir(path);
				if (!path.equals(prefs(app).getString(KEY_DIR, "")) || !usesOldDefault(app, path)) return;
				if (restored) prefs(app).edit().putBoolean(KEY_EXPLICIT, true).apply();
				else clearReceive(app);
				onChanged.run();
			} catch (Exception ignored) {
				// Retry on the next launch; never recreate a missing legacy directory.
			}
		}, "tailnova-restore-receive-choice").start();
	}

	static File defaultDir() {
		File downloads = Environment.getExternalStoragePublicDirectory(
				Environment.DIRECTORY_DOWNLOADS);
		return new File(downloads, ReceiveFolders.DEFAULT_NAME);
	}

	static String receivePath(Context c) {
		return receiveDir(c).getAbsolutePath();
	}

	/** "Download/TailNova" or "SD card/Photos", not the full storage path. */
	static String receiveLabel(Context c) {
		String path = receivePath(c);
		String primary = Environment.getExternalStorageDirectory().getAbsolutePath();
		if (path.startsWith(primary + "/")) {
			return path.substring(primary.length() + 1);
		}
		if (path.startsWith("/storage/")) {
			String rest = path.substring("/storage/".length());
			int slash = rest.indexOf('/');
			if (slash > 0) {
				return c.getString(R.string.sd_card) + "/" + rest.substring(slash + 1);
			}
		}
		return path;
	}

	static void setReceive(Context c, String path, String uri) {
		prefs(c).edit()
				.putBoolean(KEY_EXPLICIT, true)
				.putString(KEY_DIR, path)
				.putString(KEY_URI, uri == null ? "" : uri)
				.apply();
	}

	static void clearReceive(Context c) {
		prefs(c).edit().remove(KEY_DIR).remove(KEY_URI).remove(KEY_EXPLICIT).apply();
	}

	static String receiveUri(Context c) {
		if (usesOldDefault(c, prefs(c).getString(KEY_DIR, ""))) return null;
		String u = prefs(c).getString(KEY_URI, "");
		return u == null || u.isEmpty() ? null : u;
	}

	private static final String KEY_VIEWER = "folder_viewer";

	static String folderViewer(Context context) {
		return prefs(context).getString(KEY_VIEWER, "");
	}

	static void setFolderViewer(Context context, String component) {
		prefs(context).edit().putString(KEY_VIEWER, component).apply();
	}

	private static android.content.SharedPreferences prefs(Context c) {
		return c.getApplicationContext()
				.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
	}
}
