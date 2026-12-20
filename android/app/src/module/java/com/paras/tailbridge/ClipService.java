// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.system.Os;
import java.io.*;
import java.nio.charset.StandardCharsets;

/** One root Binder operation per invocation. */
public final class ClipService {
	private ClipService() {}

	public static void main(String[] args) {
		try {
			if (args.length != 1 || Os.getuid() != 0) System.exit(2);
			if ("owner".equals(args[0])) System.exit(SystemClipboard.ownerReady() ? 0 : 2);
			else if ("write".equals(args[0])) writeOnce();
			else System.exit(2);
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
}
