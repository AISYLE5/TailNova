// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.database.Cursor;
import java.util.HashSet;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/** Copies a shared/picked content:// URI into a cache file we can send. */
final class Stage {

	private Stage() {}

	// Keep active cache entries out of startup cleanup, even across activities.
	private static final Set<File> active = java.util.concurrent.ConcurrentHashMap.newKeySet();
	private static final int COPY_BUFFER_SIZE = 64 * 1024;
	private static final java.util.regex.Pattern RESERVED_NAME = java.util.regex.Pattern.compile(
			"con|prn|aux|nul|conin\\$|conout\\$|com[0-9¹²³]|lpt[0-9¹²³]");

	static void retain(File file) { active.add(file); }
	static boolean busy(File file) { return active.contains(file); }
	static void release(File file) { active.remove(file); }
	static void discard(File file) { release(file); file.delete(); }

	// A clipboard image is distinct from an image file chosen in the picker.
	// Encode that image as a PNG, like the desktop clipboard path.
	static File image(Context ctx, Uri uri) throws Exception {
		ContentResolver resolver = ctx.getContentResolver();
		BitmapFactory.Options bounds = new BitmapFactory.Options();
		bounds.inJustDecodeBounds = true;
		try (InputStream in = resolver.openInputStream(uri)) {
			if (in == null) throw new java.io.IOException();
			BitmapFactory.decodeStream(in, null, bounds);
		}
		if (bounds.outWidth <= 0 || bounds.outHeight <= 0 ||
				(long) bounds.outWidth * bounds.outHeight > 32L * 1024 * 1024)
			throw new java.io.IOException("image too large");
		File dir = new File(ctx.getCacheDir(), "share");
		if (!dir.mkdirs() && !dir.isDirectory()) throw new java.io.IOException();
		File file = File.createTempFile("Clipboard-", ".png", dir);
		retain(file);
		Bitmap bitmap = null;
		try {
			try (InputStream in = resolver.openInputStream(uri)) {
				if (in == null) throw new java.io.IOException();
				bitmap = BitmapFactory.decodeStream(in);
			}
			if (bitmap == null || (long) bitmap.getWidth() * bitmap.getHeight() > 32L * 1024 * 1024)
				throw new java.io.IOException("invalid image");
			try (OutputStream out = new FileOutputStream(file)) {
				if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) throw new java.io.IOException();
			}
			if (file.length() <= 0 || file.length() > 64L * 1024 * 1024)
				throw new java.io.IOException("image too large");
			return file;
		} catch (Exception | OutOfMemoryError failure) {
			discard(file);
			throw new java.io.IOException("cannot stage clipboard image", failure);
		} finally { if (bitmap != null) bitmap.recycle(); }
	}

	// SAF trees do not have a single byte length. Create one local ZIP before
	// passing it to the existing sized file-transfer channel, even for one peer.
	private static File folder(Context ctx, Uri tree, File dir) throws Exception {
		if (!dir.mkdirs() && !dir.isDirectory()) throw new java.io.IOException();
		String id = DocumentsContract.getTreeDocumentId(tree);
		Uri root = DocumentsContract.buildDocumentUriUsingTree(tree, id);
		String name = zipLeaf(displayName(ctx, root));
		File file = unique(dir, name + ".zip");
		retain(file);
		boolean complete = false;
		try {
			try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(file))) {
				addDirectory(ctx.getContentResolver(), tree, id, name + "/", zip,
						new HashSet<>(), new HashSet<>(), 0, new byte[COPY_BUFFER_SIZE]);
			}
			complete = true;
			return file;
		} finally {
			if (!complete) discard(file);
		}
	}

	static String zipLeaf(String name) throws java.io.IOException {
		if (name == null || name.isEmpty() || name.equals(".") || name.equals("..") ||
				name.endsWith(".") || name.endsWith(" ")) throw new java.io.IOException("invalid folder entry name");
		for (int i = 0; i < name.length(); i++) {
			char c = name.charAt(i);
			if (c < 32 || c == 127 || "/\\\\:*?\"<>|".indexOf(c) >= 0)
				throw new java.io.IOException("invalid folder entry name");
		}
		int dot = name.indexOf('.');
		int end = dot < 0 ? name.length() : dot;
		while (end > 0 && name.charAt(end - 1) == ' ') end--;
		String stem = name.substring(0, end).toLowerCase(java.util.Locale.ROOT);
		if (RESERVED_NAME.matcher(stem).matches())
			throw new java.io.IOException("reserved folder entry name");
		return name;
	}

	private static void zipEntry(ZipOutputStream zip, String path, Set<String> paths) throws Exception {
		String key = (path.endsWith("/") ? path.substring(0, path.length() - 1) : path)
				.toLowerCase(java.util.Locale.ROOT);
		if (paths.size() >= 100000 || path.getBytes(java.nio.charset.StandardCharsets.UTF_8).length > 65535 ||
				!paths.add(key)) throw new java.io.IOException("invalid or duplicate folder entry");
		zip.putNextEntry(new ZipEntry(path));
	}

	private static void addDirectory(ContentResolver resolver, Uri tree, String id, String path,
			ZipOutputStream zip, Set<String> directories, Set<String> paths, int depth, byte[] buffer) throws Exception {
		if (depth > 128 || !directories.add(id)) throw new java.io.IOException("folder cycle or depth");
		zipEntry(zip, path, paths);
		zip.closeEntry();
		Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
		String[] projection = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE};
		try (Cursor rows = resolver.query(children, projection, null, null, null)) {
			if (rows == null) throw new java.io.IOException("cannot read folder");
			while (rows.moveToNext()) {
				String child = rows.getString(0), name = zipLeaf(rows.getString(1)), type = rows.getString(2);
				if (child == null || child.isEmpty()) throw new java.io.IOException("invalid document ID");
				if (Document.MIME_TYPE_DIR.equals(type)) {
					addDirectory(resolver, tree, child, path + name + "/", zip, directories, paths, depth + 1, buffer);
				} else {
					zipEntry(zip, path + name, paths);
					Uri doc = DocumentsContract.buildDocumentUriUsingTree(tree, child);
					try (InputStream input = resolver.openInputStream(doc)) {
						if (input == null) throw new java.io.IOException("cannot read file");
						copy(input, zip, -1, buffer);
					}
					zip.closeEntry();
				}
			}
		}
	}

	// A null result means the daemon acknowledged the stream. Never replay
	// after the first body byte, including when a reply is lost.
	static File prepare(Context ctx, Uri uri, File dir, String target) throws Exception {
		if ("file".equals(uri.getScheme())) {
			File shared = new File(uri.getPath()).getCanonicalFile();
			if (!new File(ctx.getCacheDir(), "share").getCanonicalFile().equals(shared.getParentFile()))
				throw new SecurityException();
			retain(shared);
			return shared;
		}
		if (DocumentsContract.isTreeUri(uri) && uri.getPathSegments().size() == 2) return folder(ctx, uri, dir);
		String name = displayName(ctx, uri);
		ContentResolver resolver = ctx.getContentResolver();
		File file = null;
		boolean complete = false;
		try {
			try (android.content.res.AssetFileDescriptor fd = resolver.openAssetFileDescriptor(uri, "r")) {
				if (fd == null) throw new java.io.IOException();
				long length = fd.getLength();
				try (InputStream input = fd.createInputStream()) {
					if (target != null && length >= 0) {
						stream(target, name, length, input);
						return null;
					}
					if (!dir.mkdirs() && !dir.isDirectory()) throw new java.io.IOException();
					file = unique(dir, name);
					retain(file);
					try (OutputStream out = new FileOutputStream(file)) {
						copy(input, out, -1);
					}
				}
			}
			complete = true;
			return file;
		} finally {
			if (!complete && file != null) discard(file);
		}
	}

	private static void copy(InputStream in, OutputStream out, long left) throws Exception {
		copy(in, out, left, new byte[COPY_BUFFER_SIZE]);
	}

	private static void copy(InputStream in, OutputStream out, long left, byte[] buf) throws Exception {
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
