// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

public final class ClipRequestTest {
	private static final String id = ClipRequest.newId();

	private static ClipRequest roundTrip(String target, String text) throws IOException {
		ByteArrayOutputStream buffer = new ByteArrayOutputStream();
		new ClipRequest(id, target, text).write(new DataOutputStream(buffer));
		DataInputStream in = new DataInputStream(new ByteArrayInputStream(buffer.toByteArray()));
		String job = in.readUTF(), peer = in.readUTF();
		byte[] payload = in.readNBytes(in.readInt());
		check(in.available() == 0, "trailing bytes after request");
		return new ClipRequest(job, peer, new String(payload, StandardCharsets.UTF_8));
	}

	private static void reject(String target, String text) throws IOException {
		reject(id, target, text);
	}

	private static void reject(String requestId, String target, String text) {
		try {
			new ClipRequest(requestId, target, text);
			throw new AssertionError("Accepted invalid request");
		} catch (IOException expected) {
			// Expected: invalid IPC requests must be rejected before writing.
		}
	}

	public static void main(String[] args) throws Exception {
		for (String os : new String[]{"android", "Windows", "LINUX"})
			check(ClipRequest.clipboardPeer(os), "supported peer " + os);
		for (String os : new String[]{"", "ios", "macos", "other"})
			check(!ClipRequest.clipboardPeer(os), "unsupported peer " + os);
		for (String text : new String[]{"中文🌐\r\nline 2", "a".repeat(ClipRequest.LIMIT),
				"🌐".repeat(ClipRequest.LIMIT / 4), "中".repeat(ClipRequest.LIMIT / 3) + "a"}) {
			ClipRequest request = roundTrip("pc_1", text);
			check(request.id.equals(id) && "pc_1".equals(request.target) && text.equals(request.text),
					"IPC round trip");
		}
		check(roundTrip("a".repeat(96), "text").target.length() == 96, "maximum target length");
		reject(id, "a".repeat(97), "text");
		for (String badId : new String[]{"", "0".repeat(31), "0".repeat(33), "g".repeat(32)}) {
			reject(badId, "pc", "text");
		}
		reject("pc_1 pc_2", "text");
		reject("", "text");
		reject("pc", "");
		reject("pc", "\0");
		reject("pc", "\ud800");
		reject("pc", "\udfff");
		reject("pc", "🌐".repeat(ClipRequest.LIMIT / 4) + "a");
		reject("pc", "a".repeat(ClipRequest.LIMIT + 1));
		System.out.println("PASS ClipRequest");
	}
}
