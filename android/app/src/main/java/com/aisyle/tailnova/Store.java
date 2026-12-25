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

	private Store() {}

	private static File downloads() {
		return Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
	}

	static File receiveDir(Context c) {
		return ReceiveFolders.resolve(downloads(), prefs(c).getString(KEY_DIR, ""));
	}

	static File defaultDir() {
		return ReceiveFolders.resolve(downloads(), null);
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

	// Keep the core mutation and its app-side mirror in the same serialized
	// transaction, including when an activity is recreated during a change.
	static synchronized void setReceive(Context c, String path, String uri, boolean reset) throws Exception {
		Api.setReceiveDir(path);
		android.content.SharedPreferences.Editor edit = prefs(c).edit();
		if (reset) edit.remove(KEY_DIR).remove(KEY_URI);
		else edit.putString(KEY_DIR, path).putString(KEY_URI, uri == null ? "" : uri);
		edit.apply();
	}

	static String receiveUri(Context c) {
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
