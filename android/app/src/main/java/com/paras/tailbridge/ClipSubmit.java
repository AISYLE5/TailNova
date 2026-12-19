// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.util.Base64;

final class ClipSubmit {
	private static final String CLIENT = "/data/adb/tailscale/scripts/tailscaled.clipboard";
	private ClipSubmit() {}

	static final class Busy extends Exception {}

	static String enqueue(String target, String text) throws Exception {
		String id = ClipRequest.newId();
		ByteArrayOutputStream bytes = new ByteArrayOutputStream();
		try (DataOutputStream out = new DataOutputStream(bytes)) {
			new ClipRequest(id, target, text).write(out);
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
