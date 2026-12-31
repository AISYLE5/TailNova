// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.content.Context;
import android.os.Environment;

import java.io.File;

/**
 * The small amount of state shared by the app and module.
 *
 * <p>The network core gets the same path through
 * {@code /data/adb/tailscale/taildrop.dir}, written when the folder changes.
 * Unconfigured installs use the same public Downloads subfolder in both layers.
 */
final class Store {

	private static final String PREFS = "tailnova";
	private static final String KEY_URI = "receive_uri", PENDING_URI = "receive_uri_pending";
	private static volatile String authoritativePath = "";
	private static final java.util.concurrent.atomic.AtomicBoolean reconciling = new java.util.concurrent.atomic.AtomicBoolean();

	private Store() {}

	static File defaultDir() {
		return ReceiveFolders.defaultDir(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS));
	}

	static String receivePath() { return authoritativePath; }

	static File receiveDir() {
		String path = receivePath();
		if (path.isEmpty()) throw new IllegalStateException("receive folder unknown");
		return new File(path);
	}

	static void observeReceive(String path) {
		authoritativePath = ReceiveFolders.documentId(path, Environment.getExternalStorageDirectory().getAbsolutePath()) == null ? "" : path;
	}
	static void observeReceive(Context context, String path) {
		String previous = authoritativePath;
		observeReceive(path);
		String confirmed = authoritativePath;
		if (!confirmed.isEmpty() && (!confirmed.equals(previous) || prefs(context).contains(PENDING_URI)) && reconciling.compareAndSet(false, true)) {
			Context app = context.getApplicationContext();
			new Thread(() -> {
				try { synchronized (Store.class) { reconcileGrant(app, Api.receiveDir()); } }
				catch (Exception ignored) { /* Retain until next confirmed authority. */ }
				finally { reconciling.set(false); }
			}, "tailnova-receive-grant").start();
		}
	}
	private static synchronized void reconcileGrant(Context c, String expectedPath) {
		observeReceive(expectedPath);
		if (authoritativePath.isEmpty()) return;
		String old = prefs(c).getString(KEY_URI, "");
		String pending = prefs(c).getString(PENDING_URI, "");
		String chosen = grantMatches(c, pending, expectedPath) ? pending
				: grantMatches(c, old, expectedPath) ? old : "";
		if (!chosen.equals(old)) releaseGrant(c, old);
		if (!chosen.equals(pending)) releaseGrant(c, pending);
		prefs(c).edit().putString(KEY_URI, chosen).remove(PENDING_URI).commit();
	}

	private static boolean grantMatches(Context c, String uri, String path) {
		if (uri == null || uri.isEmpty()) return false;
		android.net.Uri tree = android.net.Uri.parse(uri);
		return path.equals(treePath(tree)) && (grantFlags(c, tree) & 3) == 3;
	}


	static String receiveLabel(Context c) {
		String path = receivePath();
		if (path.isEmpty()) return c.getString(R.string.unknown_error);
		String primary = Environment.getExternalStorageDirectory().getAbsolutePath();
		if (path.startsWith(primary + "/")) return path.substring(primary.length() + 1);
		if (path.startsWith("/storage/")) {
			String rest = path.substring("/storage/".length());
			int slash = rest.indexOf('/');
			if (slash > 0) return c.getString(R.string.sd_card) + "/" + rest.substring(slash + 1);
		}
		return path;
	}

	private static int grantFlags(Context c, android.net.Uri uri) {
		for (android.content.UriPermission permission : c.getContentResolver().getPersistedUriPermissions()) {
			if (uri.equals(permission.getUri())) return (permission.isReadPermission() ? 1 : 0) | (permission.isWritePermission() ? 2 : 0);
		}
		return 0;
	}

	private static void releaseGrant(Context c, String saved) {
		if (saved == null || saved.isEmpty()) return;
		try {
			android.net.Uri uri = android.net.Uri.parse(saved);
			int flags = grantFlags(c, uri);
			if (flags != 0) c.getContentResolver().releasePersistableUriPermission(uri, flags);
		} catch (RuntimeException ignored) {}
	}

	// Record both URIs durably before changing either the grant or the core.
	static synchronized void setReceive(Context c, String path, android.net.Uri tree, int offered) throws Exception {
		if (!"/storage/emulated/0".equals(Environment.getExternalStorageDirectory().getAbsolutePath()))
			throw new SecurityException("owner storage required");
		if (tree == null && !path.equals(defaultDir().getAbsolutePath())) throw new SecurityException("tree grant required");
		if (tree != null && (!path.equals(treePath(tree)) || (offered & 3) != 3))
			throw new SecurityException("read/write tree grant required");
		if (prefs(c).contains(PENDING_URI)) reconcileGrant(c, Api.receiveDir());
		String chosen = tree == null ? "" : tree.toString();
		if (!prefs(c).edit().putString(PENDING_URI, chosen).commit()) throw new java.io.IOException("cannot record grant");
		if (tree != null) {
			if (c.checkUriPermission(tree, android.os.Process.myPid(), android.os.Process.myUid(), 3)
					!= android.content.pm.PackageManager.PERMISSION_GRANTED) throw new SecurityException("tree grant unavailable");
			c.getContentResolver().takePersistableUriPermission(tree, 3);
			if (!grantMatches(c, chosen, path)) throw new SecurityException("tree grant unavailable");
		}
		// Unknown command outcomes leave the pending grant for reconciliation.
		String confirmed = Api.setReceiveDir(path);
		observeReceive(confirmed);
		if (!path.equals(confirmed)) throw new java.io.IOException("receive directory changed");
		reconcileGrant(c, confirmed);
	}

	static String receiveUri(Context c) {
		String u = prefs(c).getString(KEY_URI, "");
		if (u == null || u.isEmpty() || authoritativePath.isEmpty()) return null;
		try {
			android.net.Uri uri = android.net.Uri.parse(u);
			return authoritativePath.equals(treePath(uri)) && (grantFlags(c, uri) & 1) != 0 ? u : null;
		} catch (RuntimeException ignored) { return null; }
	}

	static String treePath(android.net.Uri tree) {
		if (tree == null || !"content".equals(tree.getScheme()) || !"com.android.externalstorage.documents".equals(tree.getAuthority()) || !android.provider.DocumentsContract.isTreeUri(tree)) return null;
		try {
			String id = android.provider.DocumentsContract.getTreeDocumentId(tree);
			int colon = id.indexOf(':');
			if (colon <= 0) return null;
			String volume = id.substring(0, colon), rel = id.substring(colon + 1);
			String primary = Environment.getExternalStorageDirectory().getAbsolutePath();
			String base = volume.equalsIgnoreCase("primary") ? primary
					: volume.equalsIgnoreCase("home") ? primary + "/Documents" : "/storage/" + volume;
			String path = new File(base, rel).getCanonicalPath();
			String doc = ReceiveFolders.documentId(path, primary);
			if (doc == null || !primary.equals("/storage/emulated/0") || (!path.startsWith(base + "/") && !(path.equals(base) && volume.equalsIgnoreCase("home")))
					|| rel.startsWith("/")) return null;
			String relative = path.startsWith(primary + "/") ? path.substring(primary.length()+1)
					: path.substring(base.length()+1);
			String lower = relative.toLowerCase(java.util.Locale.ROOT);
			if (lower.equals("android") || (lower.startsWith("android/") &&
					!lower.equals("android/media") && !lower.startsWith("android/media/"))) return null;
			if (!(volume.equalsIgnoreCase("primary") || volume.equalsIgnoreCase("home"))) {
				if (!volume.matches("(?i)[0-9a-f]{4}-[0-9a-f]{4}|[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}")) return null;
			}
			return path;
		} catch (Exception ignored) { return null; }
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
