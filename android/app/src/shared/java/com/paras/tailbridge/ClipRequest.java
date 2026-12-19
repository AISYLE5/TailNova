// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

/** Local IPC only. The module and APK compile the same request format. */
final class ClipRequest {
	static final int LIMIT = 256 * 1024;
	final String id, target, text;

	ClipRequest(String id, String target, String text) throws IOException {
		if (!id.matches("[0-9a-f]{32}") || !target.matches("[A-Za-z0-9_-]{1,96}")
				|| !validText(text)) throw new IOException();
		this.id = id;
		this.target = target;
		this.text = text;
	}

	static String newId() { return UUID.randomUUID().toString().replace("-", ""); }

	// Count UTF-8 bytes without allocating a second copy on the UI thread.
	// String.getBytes would silently replace unpaired surrogates.
	static boolean validText(String text) {
		if (text.isEmpty() || text.length() > LIMIT) return false;
		int bytes = 0;
		for (int i = 0; i < text.length();) {
			int cp = text.codePointAt(i);
			if (cp == 0 || (cp >= 0xd800 && cp <= 0xdfff)) return false;
			bytes += cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
			if (bytes > LIMIT) return false;
			i += Character.charCount(cp);
		}
		return true;
	}

	void write(DataOutputStream out) throws IOException {
		byte[] data = text.getBytes(StandardCharsets.UTF_8);
		out.writeUTF(id);
		out.writeUTF(target);
		out.writeInt(data.length);
		out.write(data);
	}

	static ClipRequest read(DataInputStream in) throws IOException {
		String id = in.readUTF(), target = in.readUTF();
		int size = in.readInt();
		if (size < 1 || size > LIMIT) throw new IOException();
		byte[] data = new byte[size];
		in.readFully(data);
		return new ClipRequest(id, target,
				StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data)).toString());
	}
}
