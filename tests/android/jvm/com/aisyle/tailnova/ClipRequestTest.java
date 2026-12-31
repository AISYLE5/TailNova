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
	private static final String session = "a".repeat(32) + "|";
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

	private static void reject(String target, String text) {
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
		for (String text : new String[]{"中文🌐\r\nline 2", "a".repeat(ClipRequest.LIMIT),
				"🌐".repeat(ClipRequest.LIMIT / 4), "中".repeat(ClipRequest.LIMIT / 3) + "a"}) {
			ClipRequest request = roundTrip(session + "1:self|1:pc_1", text);
			check(request.id.equals(id) && (session + "1:self|1:pc_1").equals(request.target) && text.equals(request.text),
					"IPC round trip");
		}
		reject("1:a|1:b", "text"); // old ABI lacks session
		reject("G".repeat(32) + "|1:a|1:b", "text");
		check(ClipRequest.target("a".repeat(32), "1:a", "1:b").equals(session + "1:a|1:b"), "session binding");
		String max = "18446744073709551615:" + "a".repeat(96);
		check(roundTrip(session + max + "|" + max, "text").target.length() == 268, "maximum bound identity length");
		for (String bad : new String[]{"peer", "1:a", "1:a|1:b|1:c", "0:a|1:b", "01:a|1:b",
				"18446744073709551616:a|1:b", "1:a|1:" + "a".repeat(97), "1:a|1:b c",
				"1:a|:b", "1:a|1:", "1:a|1:b\n"}) reject(session + bad, "text");
		for (String badId : new String[]{"", "0".repeat(31), "0".repeat(33), "g".repeat(32)}) {
			reject(badId, session + "1:self|1:pc", "text");
		}
		reject(session + "1:self|1:pc", "");
		reject(session + "1:self|1:pc", "\0");
		reject(session + "1:self|1:pc", "\ud800");
		reject(session + "1:self|1:pc", "\udfff");
		reject(session + "1:self|1:pc", "🌐".repeat(ClipRequest.LIMIT / 4) + "a");
		reject(session + "1:self|1:pc", "a".repeat(ClipRequest.LIMIT + 1));
		System.out.println("PASS ClipRequest");
	}
}
