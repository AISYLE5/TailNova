// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.*;

public final class ClipRequestTest {
	private static final String id = ClipRequest.newId();

	private static ClipRequest roundTrip(String target, String text) throws IOException {
		ByteArrayOutputStream buffer = new ByteArrayOutputStream();
		new ClipRequest(id, target, text).write(new DataOutputStream(buffer));
		DataInputStream in = new DataInputStream(new ByteArrayInputStream(buffer.toByteArray()));
		String job = in.readUTF(), peer = in.readUTF();
		byte[] payload = in.readNBytes(in.readInt());
		if (in.available() != 0) throw new AssertionError();
		return new ClipRequest(job, peer, new String(payload, java.nio.charset.StandardCharsets.UTF_8));
	}

	private static void reject(String target, String text) throws IOException {
		try {
			roundTrip(target, text);
			throw new AssertionError("Accepted invalid request");
		} catch (IOException expected) { }
	}

	public static void main(String[] args) throws Exception {
		for (String text : new String[]{"中文🌐\r\nline 2", "a".repeat(ClipRequest.LIMIT),
				"🌐".repeat(ClipRequest.LIMIT / 4), "中".repeat(ClipRequest.LIMIT / 3) + "a"}) {
			ClipRequest request = roundTrip("pc_1", text);
			if (!request.id.equals(id) || !"pc_1".equals(request.target) || !text.equals(request.text))
				throw new AssertionError("IPC round trip");
		}
		reject("pc_1 pc_2", "text");
		reject("", "text");
		reject("pc", "");
		reject("pc", "\0");
		reject("pc", "\ud800");
		reject("pc", "\udfff");
		reject("pc", "🌐".repeat(ClipRequest.LIMIT / 4) + "a");
		reject("pc", "a".repeat(ClipRequest.LIMIT + 1));
		System.out.println("Single-peer clipboard IPC: PASS");
	}
}
