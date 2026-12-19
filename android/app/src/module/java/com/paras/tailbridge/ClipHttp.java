// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

/** A single bounded HTTP PUT. Never follow redirects or retry clipboard writes. */
final class ClipHttp {
	static final int PORT = 43821;
	private static final String READY = "HTTP/1.1 100 Continue\r\n\r\n";
	private static final String WRITTEN = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
	private static final String ACCEPTED = "HTTP/1.1 202 Accepted\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";

	interface Receiver { boolean write(String text) throws Exception; }

	private final DataInputStream in;
	private final OutputStream out;

	ClipHttp(InputStream input, OutputStream output) {
		in = new DataInputStream(new BufferedInputStream(input));
		out = output;
	}

	private static String prefix(String id, String ip) {
		return "PUT /clipboard/" + id + " HTTP/1.1\r\nHost: " + ip + ":" + PORT
				+ "\r\nContent-Type: text/plain; charset=utf-8\r\nExpect: 100-continue\r\nConnection: close\r\nContent-Length: ";
	}

	private void header(String value) throws IOException {
		out.write(value.getBytes(StandardCharsets.US_ASCII));
		out.flush();
	}

	private String header() throws IOException {
		byte[] data = new byte[516];
		for (int i = 0; i < data.length; i++) {
			data[i] = in.readByte();
			if (i >= 3 && data[i] == 10 && data[i-1] == 13 && data[i-2] == 10 && data[i-3] == 13)
				return new String(data, 0, i + 1, StandardCharsets.US_ASCII);
		}
		throw new IOException();
	}

	void send(String target, String ip, String text) throws IOException {
		if (!ClipRequest.validText(text)) throw new IOException();
		byte[] data = text.getBytes(StandardCharsets.UTF_8);
		header(prefix(target, ip) + data.length + "\r\n\r\n");
		if (!READY.equals(header()) || in.available() != 0) throw new IOException();
		out.write(data);
		out.flush();
		if (!WRITTEN.equals(header())) throw new IOException();
	}

	void receive(String local, String ip, Receiver sink) throws Exception {
		String request = header();
		String start = prefix(local, ip);
		if (!request.startsWith(start) || in.available() != 0) throw new IOException();
		int size;
		try {
			size = Integer.parseInt(request.substring(start.length(), request.length() - 4));
		} catch (NumberFormatException malformed) { throw new IOException(); }
		if (size < 1 || size > ClipRequest.LIMIT || !request.equals(start + size + "\r\n\r\n"))
			throw new IOException();
		header(READY);
		byte[] data = new byte[size];
		in.readFully(data);
		String text = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data)).toString();
		if (in.available() != 0 || !ClipRequest.validText(text) || !sink.write(text)) throw new IOException();
		header(ACCEPTED);
	}
}
