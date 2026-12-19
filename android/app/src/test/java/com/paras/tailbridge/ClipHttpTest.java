// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.*;
import java.nio.charset.StandardCharsets;

public final class ClipHttpTest {
	private static final String IP = "100.64.0.2";
	private static final String ID = "123:phone";

	private static void reject(String request) throws Exception {
		ByteArrayInputStream input = new ByteArrayInputStream(request.getBytes(StandardCharsets.US_ASCII));
		ByteArrayOutputStream output = new ByteArrayOutputStream();
		try {
			new ClipHttp(input, output).receive(ID, IP, text -> { throw new AssertionError("unexpected write"); });
			throw new AssertionError("accepted invalid header");
		} catch (IOException expected) {
			if (output.size() != 0) throw new AssertionError("invited invalid upload");
		}
	}

	private static void body(String request, byte[] bytes, String expected) throws Exception {
		ByteArrayOutputStream reply = new ByteArrayOutputStream();
		InputStream input = new SequenceInputStream(
				new ByteArrayInputStream(request.getBytes(StandardCharsets.US_ASCII)), new ByteArrayInputStream(bytes));
		try {
			new ClipHttp(input, reply).receive(ID, IP, text -> {
				if (!text.equals(expected)) throw new AssertionError("wrong text");
				return true;
			});
			if (expected == null || !reply.toString("US-ASCII").contains("202 Accepted"))
				throw new AssertionError();
		} catch (IOException failure) {
			if (expected != null || reply.toString("US-ASCII").contains("202 Accepted")) throw failure;
		}
	}

	public static void main(String[] args) throws Exception {
		ByteArrayOutputStream sent = new ByteArrayOutputStream();
		try {
			new ClipHttp(new ByteArrayInputStream("HTTP/1.1 403 Forbidden\r\n\r\n".getBytes()), sent)
					.send(ID, IP, "secret");
			throw new AssertionError();
		} catch (IOException rejected) { }
		String header = sent.toString("US-ASCII");
		if (header.contains("secret") || !header.contains("Content-Length: 6\r\n")) throw new AssertionError();
		reject(header.replace(ID, "123:other"));
		reject(header.replace(IP, "127.0.0.1"));
		reject(header.replace("PUT ", "POST "));
		reject(header.replace("Length: 6", "Length: 262145"));
		reject(header.replace("Length: 6", "Length: 0"));
		reject(header.replace("Length: 6", "Length: 6\r\nContent-Length: 6"));
		reject(header + "secret");
		reject("a".repeat(600));
		body(header, "中文".getBytes(StandardCharsets.UTF_8), "中文");
		body(header, new byte[6], null);
		body(header, new byte[]{-1, 1, 2, 3, 4, 5}, null);
		body(header, new byte[]{1, 2}, null);
		String limit = "🌐".repeat(65536);
		body(header.replace("Length: 6", "Length: 262144"), limit.getBytes(StandardCharsets.UTF_8), limit);
		System.out.println("Clipboard HTTP authorization, bounds and UTF-8: PASS");
	}
}
