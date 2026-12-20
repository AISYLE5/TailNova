// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.io.*;
import java.nio.charset.StandardCharsets;

final class ClipSubmit {
	private ClipSubmit() {}
	static final class Busy extends Exception {}

	static boolean send(String target, String text, Runnable queued) throws Exception {
		String id = ClipRequest.newId();
		ClipRequest request = new ClipRequest(id, target, text);
		return exchange(id, request, queued);
	}

	private static boolean exchange(String id, ClipRequest request, Runnable queued) throws Exception {
		Process channel = Root.channel(request == null ? Root.Channel.status : Root.Channel.enqueue);
		java.util.concurrent.ScheduledFuture<?> timeout = Root.after(120_000, channel::destroy);
		try (BufferedReader reply = new BufferedReader(new InputStreamReader(
				channel.getInputStream(), StandardCharsets.US_ASCII))) {
			try (DataOutputStream out = new DataOutputStream(channel.getOutputStream())) {
				if (request == null) out.writeBytes(id);
				else request.write(out);
			}
			if (request != null) {
				String ack = reply.readLine();
				if ("busy".equals(ack)) throw new Busy();
				if (!"queued".equals(ack)) throw new IOException();
				queued.run();
			}
			try {
				String result = reply.readLine();
				if (result == null) throw new EOFException();
				return "done 1".equals(result);
			} catch (IOException disconnected) {
				// Reconnect by ID only. Never submit the same body again.
				if (request == null) return false;
				try { return exchange(id, null, null); }
				catch (Exception unavailable) { return false; }
			}
		} finally {
			timeout.cancel(false);
			channel.destroy();
		}
	}
}
