// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.List;
import java.util.UUID;

/** Only U/I framing and submission; the APK does not handle the wire protocol. */
final class ClipSubmit {
	static final int LIMIT = 256 * 1024;
	static final int MAX_TARGETS = 8;
	private static final String CLIENT = "/data/adb/tailscale/scripts/tailscaled.clipboard";
	private ClipSubmit() {}

	static final class Busy extends Exception {}

	static String enqueue(List<String> targets, String text) throws Exception {
		String id = UUID.randomUUID().toString().replace("-", "");
		ByteArrayOutputStream bytes = new ByteArrayOutputStream();
		try (DataOutputStream out = new DataOutputStream(bytes)) {
			out.writeUTF(id);
			out.writeByte(targets.size());
			for (String peer : targets) out.writeUTF(peer);
			byte[] utf8 = text.getBytes(StandardCharsets.UTF_8);
			out.writeInt(utf8.length);
			out.write(utf8);
		}
		// Only the root shell's stdin and IPC carry the payload, never a process
		// argument, public Intent, temporary file or log. Retries use the same ID.
		String reply = invoke("enqueue", Base64.getEncoder().encodeToString(bytes.toByteArray()));
		if ("busy".equals(reply)) throw new Busy();
		if (!"queued".equals(reply)) throw new java.io.IOException();
		return id;
	}

	static String status(String id) throws Exception { return invoke("status", id); }

	private static String invoke(String op, String input) throws Exception {
		return Root.shClipboard("( printf '%s' '" + input + "' | /system/bin/sh "
				+ CLIENT + " " + op + " )", 14_000);
	}
}
