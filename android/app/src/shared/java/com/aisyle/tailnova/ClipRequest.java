// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

/** Local IPC only. The module and APK compile the same request format. */
final class ClipRequest {
	static final int LIMIT = 256 * 1024;
	final String id, target, text;

	ClipRequest(String id, String target, String text) throws IOException {
		if (!id.matches("[0-9a-f]{32}") || !validTarget(target)
				|| !validText(text)) throw new IOException();
		this.id = id;
		this.target = target;
		this.text = text;
	}

	/** Canonical owner:node identities; no address/hostname fallback. */
	static boolean validKey(String key) {
		if (key == null || !key.matches("[1-9][0-9]{0,19}:[A-Za-z0-9_-]{1,96}")) return false;
		int colon = key.indexOf(':');
		if (colon < 20) return true;
		return key.substring(0, colon).compareTo("18446744073709551615") <= 0;
	}

	static boolean validSession(String session) {
		return session != null && session.matches("[0-9a-f]{32}");
	}

	static boolean validTarget(String target) {
		if (target == null || target.length() > 268) return false;
		int first = target.indexOf('|'), second = target.indexOf('|', first + 1);
		return first == 32 && second > first && validSession(target.substring(0, first))
				&& validKey(target.substring(first + 1, second)) && validKey(target.substring(second + 1));
	}

	static String target(String session, String account, String peer) {
		if (!validSession(session) || !validKey(account) || !validKey(peer))
			throw new IllegalArgumentException("invalid session or peer identity");
		return session + "|" + account + "|" + peer;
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
}
