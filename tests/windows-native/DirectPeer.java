// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.concurrent.TimeUnit;

public class DirectPeer {
	private static final String PC = "127.0.0.1", PHONE = "127.0.0.2";

	private static void send(String source, String target, boolean allowed) throws Exception {
		try (Socket socket = new Socket()) {
			socket.bind(new InetSocketAddress(source, 0));
			socket.connect(new InetSocketAddress(PC, ClipHttp.PORT), 2000);
			socket.setSoTimeout(4000);
			try {
				new ClipHttp(socket.getInputStream(), socket.getOutputStream())
						.send(target, PC, "手机 → Windows\r\n");
				if (!allowed) throw new AssertionError("accepted invalid writer");
			} catch (IOException failure) {
				if (allowed || failure instanceof SocketTimeoutException) throw failure;
			}
		}
	}

	public static void main(String[] args) throws Exception {
		try (ServerSocket phone = new ServerSocket()) {
			phone.setReuseAddress(true);
			phone.bind(new InetSocketAddress(PHONE, ClipHttp.PORT));
			phone.setSoTimeout(12000);
			Process windows = new ProcessBuilder(args[0]).inheritIO().start();
			try {
				try (Socket incoming = phone.accept()) {
					incoming.setSoTimeout(4000);
					if (!PC.equals(incoming.getInetAddress().getHostAddress())) throw new AssertionError();
					new ClipHttp(incoming.getInputStream(), incoming.getOutputStream())
							.receive("123:phone", PHONE, text -> {
								Files.writeString(Path.of("result"), text, StandardCharsets.UTF_8);
								return true;
							});
				}
				send("127.0.0.3", "123:pc", false);
				send(PHONE, "123:other", false);
				send(PHONE, "123:pc", true);
				Files.writeString(Path.of("finish"), "ok");
				if (!windows.waitFor(20, TimeUnit.SECONDS) || windows.exitValue() != 0)
					throw new AssertionError("native integration failed");
			} finally {
				if (windows.isAlive()) windows.destroyForcibly();
			}
		}
	}
}
