// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.*;
import java.nio.charset.StandardCharsets;

final class ClipSubmit {
	private ClipSubmit() {}
	static final class Busy extends Exception {}
	static final int FAILED = 0, WRITTEN = 1, ACCEPTED = 2;

	@FunctionalInterface
	interface Channels {
		Process open(Root.Channel operation) throws IOException;
	}

	static int send(String target, String text, Runnable queued) throws Exception {
		return send(target, text, queued, Root::channel);
	}

	static int send(String target, String text, Runnable queued, Channels channels) throws Exception {
		String id = ClipRequest.newId();
		return exchange(id, new ClipRequest(id, target, text), queued, channels);
	}

	private static int exchange(String id, ClipRequest request, Runnable queued, Channels channels) throws Exception {
		Process channel = channels.open(request == null ? Root.Channel.status : Root.Channel.enqueue);
		java.util.concurrent.ScheduledFuture<?> timeout = Root.after(120_000, channel::destroy);
		try (BufferedReader reply = new BufferedReader(new InputStreamReader(
				channel.getInputStream(), StandardCharsets.US_ASCII))) {
			try (DataOutputStream out = new DataOutputStream(channel.getOutputStream())) {
				if (request == null) out.writeBytes(id);
				else request.write(out);
			}
			if (request != null) {
				String ack = reply.readLine();
				if (ack == null) throw new EOFException();
				if ("busy".equals(ack)) throw new Busy();
				if (!"queued".equals(ack)) return FAILED;
				queued.run();
			}
			String result = reply.readLine();
			if (result == null) throw new EOFException();
			if ("done 1".equals(result)) return WRITTEN;
			if ("done 2".equals(result)) return ACCEPTED;
			return FAILED;
		} catch (IOException disconnected) {
			if (request == null) return FAILED;
		} finally {
			timeout.cancel(false);
			channel.destroy();
		}
		// A lost queue acknowledgement is also an uncertain submission.
		// Close the original channel first and query only its ID; never replay.
		try { return exchange(id, null, null, channels); }
		catch (Exception unavailable) { return FAILED; }
	}
}
