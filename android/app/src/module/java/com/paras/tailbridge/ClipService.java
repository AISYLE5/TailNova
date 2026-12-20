// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.SystemClock;
import android.system.Os;
import java.util.concurrent.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Base64;

/** Module-only app_process entry point. Only root peers may submit clipboard jobs. */
public final class ClipService {
	private static final String SOCKET = "tailscaled-reborn.clipboard";
	private static final int SOCKET_TIMEOUT = 10_000;
	private static final ClipJobs JOBS = new ClipJobs();

	private ClipService() {}

	public static void main(String[] args) {
		try {
			if (args.length < 1 || Os.getuid() != 0) System.exit(2);
			if ("owner".equals(args[0])) System.exit(SystemClipboard.ownerReady() ? 0 : 2);
			else if ("write".equals(args[0])) writeOnce();
			else if ("serve".equals(args[0])) serve();
			else client(args);
		} catch (Exception | LinkageError ignored) {
			// Never print exception details: payloads and clipboard contents are private.
			System.exit(2);
		}
	}

	private static boolean authorized() throws Exception {
		System.out.write('?');
		System.out.flush();
		return System.in.read() == 'Y' && SystemClipboard.ownerReady();
	}

	private static void writeOnce() throws Exception {
		DataInputStream input = new DataInputStream(System.in);
		int n = input.readInt();
		if (n <= 0 || n > ClipRequest.LIMIT) throw new IOException();
		byte[] bytes = new byte[n];
		input.readFully(bytes);
		String text = StandardCharsets.UTF_8.newDecoder().decode(java.nio.ByteBuffer.wrap(bytes)).toString();
		if (!ClipRequest.validText(text) || !authorized() ||
				!SystemClipboard.write(text, ClipService::authorized)) throw new IOException();
		System.out.write('Y');
		System.out.flush();
	}

	private static void serve() throws Exception {
		try (LocalServerSocket listener = new LocalServerSocket(SOCKET)) {
			ClipDaemon.start();
			ThreadPoolExecutor clients = new ThreadPoolExecutor(2, 2, 0, TimeUnit.SECONDS,
					new ArrayBlockingQueue<>(8));
			for (;;) {
				LocalSocket client = listener.accept();
				try {
					if (client.getPeerCredentials().getUid() != 0) { client.close(); continue; }
					clients.execute(() -> serveClient(client));
				} catch (Exception ignored) { client.close(); }
			}
		} finally {
			JOBS.close();
		}
	}

	private static void serveClient(LocalSocket client) {
		try (LocalSocket socket = client) {
			socket.setSoTimeout(SOCKET_TIMEOUT);
			DataInputStream in = new DataInputStream(socket.getInputStream());
			DataOutputStream out = new DataOutputStream(socket.getOutputStream());
			out.writeUTF(dispatch(in));
			out.flush();
		} catch (Exception ignored) { /* bad or disconnected client */ }
	}

	private static String dispatch(DataInputStream in) throws Exception {
		switch (in.readUTF()) {
		case "enqueue":
			ClipRequest request = ClipRequest.read(in);
			return JOBS.enqueue(request.id, () -> ClipDaemon.send(request));
		case "status":
			return JOBS.await(readId(in));
		default:
			throw new IOException();
		}
	}

	private static String readId(DataInputStream in) throws IOException {
		String id = in.readUTF();
		if (!id.matches("[0-9a-f]{32}")) throw new IOException();
		return id;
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

	// The abstract socket elects exactly one server even on simultaneous
	// cold starts. Only retry before any client bytes have been written.
	private static LocalSocket connect() throws IOException {
		long until = SystemClock.elapsedRealtime() + 3500;
		boolean started = false;
		for (;;) {
			LocalSocket socket = new LocalSocket();
			try {
				socket.connect(new LocalSocketAddress(SOCKET));
				return socket;
			} catch (IOException unavailable) {
				socket.close();
				if (SystemClock.elapsedRealtime() >= until) throw unavailable;
				if (!started) {
					File devNull = new File("/dev/null");
					new ProcessBuilder("/system/bin/nohup", "/data/adb/tailscale/scripts/tailscaled.clipboard", "serve")
							.redirectInput(devNull).redirectOutput(devNull).redirectError(devNull).start();
					started = true;
				}
				SystemClock.sleep(40);
			}
		}
	}

	private static void client(String[] args) throws Exception {
		String command = args[0];
		int limit;
		switch (command) {
		case "enqueue": limit = 360_000; break;
		case "status": limit = 32; break;
		default: throw new IOException();
		}
		byte[] input = limited(System.in, limit);
		try (LocalSocket socket = connect()) {
			if (socket.getPeerCredentials().getUid() != 0) throw new IOException();
			socket.setSoTimeout(SOCKET_TIMEOUT);
			DataOutputStream out = new DataOutputStream(socket.getOutputStream());
			out.writeUTF(command);
			switch (command) {
			case "status": out.writeUTF(new String(input, StandardCharsets.US_ASCII)); break;
			case "enqueue": out.write(Base64.getDecoder().decode(input)); break;
			}
			out.flush();
			System.out.println(new DataInputStream(socket.getInputStream()).readUTF());
		}
	}
}
