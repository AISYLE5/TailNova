// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.SystemClock;
import android.system.Os;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.Set;

/** Module-only app_process entry point. Only root peers may enqueue or dispatch. */
public final class ClipService {
	private static final String SOCKET = "tailscaled-reborn.clip2.v1";
	private static final int SOCKET_TIMEOUT = 10_000;
	private static final int WIRE_LIMIT = 350_000;
	static final int MAX_TARGETS = 8;
	private static final ClipJobs JOBS = new ClipJobs();

	private ClipService() {}

	public static void main(String[] args) {
		try {
			if (args.length != 1 || Os.getuid() != 0) System.exit(2);
			if ("serve".equals(args[0])) serve();
			else client(args[0]);
		} catch (Exception | LinkageError ignored) {
			// Never print exception details: payloads and clipboard contents are private.
			System.exit(2);
		}
	}

	private static void serve() throws Exception {
		try (LocalServerSocket listener = new LocalServerSocket(SOCKET)) {
			for (;;) {
				try (LocalSocket socket = listener.accept()) {
					if (socket.getPeerCredentials().getUid() != 0) continue;
					socket.setSoTimeout(SOCKET_TIMEOUT);
					DataInputStream in = new DataInputStream(socket.getInputStream());
					DataOutputStream out = new DataOutputStream(socket.getOutputStream());
					out.writeUTF(dispatch(in));
					out.flush();
				} catch (Exception ignored) {
					// Bad or disconnected requests must not stop the listener.
				}
			}
		} finally {
			JOBS.close();
		}
	}

	private static String dispatch(DataInputStream in) throws Exception {
		switch (in.readUTF()) {
		case "receive":
			String raw = new String(readFrame(in, WIRE_LIMIT), StandardCharsets.US_ASCII);
			return Integer.toString(ClipDaemon.receive(raw, SystemClock.elapsedRealtime() + 7000));
		case "enqueue":
			String id = readId(in);
			int count = in.readUnsignedByte();
			if (count < 1 || count > MAX_TARGETS) throw new IOException();
			Set<String> targets = new java.util.LinkedHashSet<>();
			for (int i = 0; i < count; i++) {
				String target = in.readUTF();
				if (target.length() > 128 || !target.matches("[A-Za-z0-9_-]+") || !targets.add(target))
					throw new IOException();
			}
			String text = StandardCharsets.UTF_8.newDecoder().decode(
					java.nio.ByteBuffer.wrap(readFrame(in, ClipWire.LIMIT))).toString();
			if (text.isEmpty() || text.indexOf(0) >= 0) throw new IOException();
			return JOBS.enqueue(id, () -> ClipDaemon.send(targets, text));
		case "status":
			return JOBS.status(readId(in));
		default:
			throw new IOException();
		}
	}

	private static String readId(DataInputStream in) throws IOException {
		String id = in.readUTF();
		if (!id.matches("[0-9a-f]{32}")) throw new IOException();
		return id;
	}

	private static byte[] readFrame(DataInputStream in, int max) throws IOException {
		int n = in.readInt();
		if (n <= 0 || n > max) throw new IOException();
		byte[] data = new byte[n];
		in.readFully(data);
		return data;
	}

	private static byte[] limited(InputStream in, int max) throws IOException {
		ByteArrayOutputStream buf = new ByteArrayOutputStream();
		byte[] chunk = new byte[4096];
		for (int n; (n = in.read(chunk)) != -1;) {
			if (buf.size() + n > max) throw new IOException();
			buf.write(chunk, 0, n);
		}
		return buf.toByteArray();
	}

	private static void client(String command) throws Exception {
		int limit;
		switch (command) {
		case "receive": limit = WIRE_LIMIT; break;
		case "enqueue": limit = 360_000; break;
		case "status": limit = 32; break;
		default: throw new IOException();
		}
		byte[] input = limited(System.in, limit);
		try (LocalSocket socket = new LocalSocket()) {
			socket.connect(new LocalSocketAddress(SOCKET));
			if (socket.getPeerCredentials().getUid() != 0) throw new IOException();
			socket.setSoTimeout(SOCKET_TIMEOUT);
			DataOutputStream out = new DataOutputStream(socket.getOutputStream());
			out.writeUTF(command);
			if ("receive".equals(command)) out.writeInt(input.length);
			if ("status".equals(command)) out.writeUTF(new String(input, StandardCharsets.US_ASCII));
			else out.write("enqueue".equals(command) ? Base64.getDecoder().decode(input) : input);
			out.flush();
			System.out.println(new DataInputStream(socket.getInputStream()).readUTF());
		}
	}
}
