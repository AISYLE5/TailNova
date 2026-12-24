// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/** Copies a shared/picked content:// URI into a cache file we can send. */
final class Stage {

	private Stage() {}

	// Keep active cache entries out of startup cleanup, even across activities.
	private static final java.util.Set<File> active = java.util.concurrent.ConcurrentHashMap.newKeySet();

	static void retain(File file) { active.add(file); }
	static boolean busy(File file) { return active.contains(file); }
	static void release(File file) { active.remove(file); }

	static File text(Context ctx, String text) throws Exception {
		File dir = new File(ctx.getCacheDir(), "share");
		if (!dir.mkdirs() && !dir.isDirectory()) throw new java.io.IOException();
		File file = File.createTempFile("shared-", ".txt", dir);
		active.add(file);
		try (OutputStream out = new FileOutputStream(file)) {
			out.write(text.getBytes(java.nio.charset.StandardCharsets.UTF_8));
			return file;
		} catch (Exception failure) {
			release(file);
			file.delete();
			throw failure;
		}
	}

	// A null result means the daemon acknowledged the stream. Never replay
	// after the first body byte, including when a reply is lost.
	static File prepare(Context ctx, Uri uri, File dir, String target) throws Exception {
		if ("file".equals(uri.getScheme())) {
			File shared = new File(uri.getPath()).getCanonicalFile();
			if (!new File(ctx.getCacheDir(), "share").getCanonicalFile().equals(shared.getParentFile()))
				throw new SecurityException();
			active.add(shared);
			return shared;
		}
		String name = displayName(ctx, uri);
		ContentResolver resolver = ctx.getContentResolver();
		try (android.content.res.AssetFileDescriptor fd = resolver.openAssetFileDescriptor(uri, "r")) {
			if (fd == null) throw new java.io.IOException();
			long length = fd.getLength();
			try (InputStream input = fd.createInputStream()) {
				if (target != null && length >= 0) {
					stream(target, name, length, input);
					return null;
				}
				if (!dir.mkdirs() && !dir.isDirectory()) throw new java.io.IOException();
				File file = unique(dir, name);
				active.add(file);
				try (OutputStream out = new FileOutputStream(file)) {
					copy(input, out, -1);
					return file;
				} catch (Exception failure) {
					release(file);
					file.delete();
					throw failure;
				}
			}
		}
	}

	private static void copy(InputStream in, OutputStream out, long left) throws Exception {
		byte[] buf = new byte[64 * 1024];
		while (left != 0) {
			int n = in.read(buf, 0, left < 0 ? buf.length : (int) Math.min(left, buf.length));
			if (n < 0) {
				if (left > 0) throw new java.io.EOFException();
				break;
			}
			out.write(buf, 0, n);
			if (left > 0) left -= n;
		}
	}

	static void send(String target, File file) throws Exception {
		try (InputStream input = new java.io.FileInputStream(file)) {
			stream(target, file.getName(), file.length(), input);
		}
	}

	private static void stream(String target, String name, long length, InputStream input) throws Exception {
		if (!target.matches("[A-Za-z0-9_-]{1,96}") || name.indexOf('\n') >= 0 || name.indexOf('\r') >= 0)
			throw new java.io.IOException("invalid file header");
		Process channel = Root.channel(Root.Channel.file);
		java.util.concurrent.ScheduledFuture<?> timeout = Root.after(Api.sendBudgetMs(length), channel::destroy);
		try (OutputStream out = channel.getOutputStream();
				java.io.BufferedReader reply = new java.io.BufferedReader(
						new java.io.InputStreamReader(channel.getInputStream(), java.nio.charset.StandardCharsets.US_ASCII))) {
			String header = target + " " + length + " " + name + "\n";
			out.write(header.getBytes(java.nio.charset.StandardCharsets.UTF_8));
			out.flush();
			if (!"ready".equals(reply.readLine())) throw new java.io.IOException("file rejected");
			copy(input, out, length);
			out.flush();
			if (!"ok".equals(reply.readLine())) throw new java.io.IOException("send unconfirmed");
		} finally {
			timeout.cancel(false);
			channel.destroy();
		}
	}

	private static String queryDisplayName(ContentResolver resolver, Uri uri, String[] projection) {
		try (android.database.Cursor c = resolver.query(uri, projection, null, null, null)) {
			if (c != null && c.moveToFirst()) {
				int i = c.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
				if (i >= 0) return c.getString(i);
			}
		}
		return null;
	}

	private static String displayName(Context ctx, Uri uri) {
		String name = null;
		ContentResolver resolver = ctx.getContentResolver();
		try {
			name = queryDisplayName(resolver, uri, new String[]{android.provider.OpenableColumns.DISPLAY_NAME});
		} catch (Exception projectionUnsupported) {
			// Some OEM document providers reject a projection. Preserve the
			// actual file name with their default metadata query in that case.
			try { name = queryDisplayName(resolver, uri, null); }
			catch (Exception ignored) { /* fall through to path */ }
		}
		if (name == null || name.isEmpty()) {
			name = uri.getLastPathSegment();
		}
		if (name == null || name.isEmpty()) {
			name = "shared-" + System.currentTimeMillis();
		}
		return name.replaceAll("[/\\\\:*?\"<>|\\r\\n]", "_");
	}

	private static File unique(File dir, String name) throws java.io.IOException {
		if (name.equals(".") || name.equals("..")) name = "shared";
		int dot = name.lastIndexOf('.');
		String base = dot > 0 ? name.substring(0, dot) : name;
		String ext = dot > 0 ? name.substring(dot) : "";
		for (int i = 0; i < 10000; i++) {
			File f = new File(dir, i == 0 ? name : base + "-" + i + ext);
			if (f.createNewFile()) return f;
		}
		throw new java.io.IOException("too many collisions");
	}
}
