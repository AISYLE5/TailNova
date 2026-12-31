// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

final class ClipSubmit {
	private ClipSubmit() {}
	static final class Busy extends Exception {}
	static final int FAILED = 0, WRITTEN = 1, ACCEPTED = 2, CANCELLED = 3, UNCONFIRMED = 4;
	// Local-only result for a definitively rejected queue frame, not a TN1 receipt.
	static final int REJECTED = 5;

	@FunctionalInterface
	interface Channels {
		Process open(Root.Channel operation) throws IOException;
	}

	static int send(String target, String text, Runnable queued, SendCancellation cancel) throws Exception {
		return send(target, text, queued, cancel, Root::channel);
	}

	static int send(String target, String text, Runnable queued, SendCancellation cancel, Channels channels) throws Exception {
		if (cancel.requested()) return CANCELLED;
		String id = ClipRequest.newId();
		AtomicInteger cancelReceipt = new AtomicInteger(-1);
		try {
			int result = exchange(id, new ClipRequest(id, target, text), queued, cancel, cancelReceipt, channels);
			if (result >= 0) return result;
			// A lost acknowledgement is uncertain. Query only the original ID;
			// never enqueue it again.
			try { return exchange(id, null, null, cancel, cancelReceipt, channels); }
			catch (IOException unavailable) { return UNCONFIRMED; }
		} catch (SendCancellation.Cancelled e) {
			int receipt = cancelReceipt.get();
			return receipt >= 0 ? receipt : UNCONFIRMED;
		}
	}

	private static int receipt(String line) {
		if (line != null && line.length() == 6 && line.startsWith("done ")) {
			int result = line.charAt(5) - '0';
			if (result >= FAILED && result <= UNCONFIRMED) return result;
		}
		return -1;
	}

	private static int exchange(String id, ClipRequest request, Runnable queued, SendCancellation cancel,
			AtomicInteger cancelReceipt, Channels channels) throws Exception {
		Process channel = channels.open(request == null ? Root.Channel.status : Root.Channel.enqueue);
		java.util.concurrent.ScheduledFuture<?> timeout = Root.after(120_000, () -> Root.destroyLater(channel));
		AtomicBoolean cancelling = new AtomicBoolean();
		CountDownLatch cancelled = new CountDownLatch(1);
		Runnable stop = () -> {
			if (!cancelling.compareAndSet(false, true)) return;
			try {
				int result = receipt(Root.cancelTransfer(channels.open(Root.Channel.cancel), "clip", id));
				if (result >= 0) cancelReceipt.set(result);
			} catch (Exception ignored) {}
			finally {
				cancelled.countDown();
				channel.destroy();
			}
		};
		try (SendCancellation.Registration operation = cancel.onCancel(stop);
				BufferedReader reply = new BufferedReader(new InputStreamReader(
						channel.getInputStream(), StandardCharsets.US_ASCII))) {
			try (DataOutputStream out = new DataOutputStream(channel.getOutputStream())) {
				cancel.check();
				if (request == null) out.writeBytes(id);
				else request.write(out);
			}
			if (request != null) {
				String ack = reply.readLine();
				if (ack == null) throw new EOFException();
				if ("busy".equals(ack)) throw new Busy();
				int terminal = receipt(ack);
				if (terminal >= 0) return terminal;
				if ("invalid".equals(ack)) return REJECTED;
				if (!"queued".equals(ack)) return -1;
				queued.run();
			}
			String line = reply.readLine();
			if (line == null) throw new EOFException();
			int result = receipt(line);
			return result >= 0 ? result : request == null ? UNCONFIRMED : -1;
		} catch (IOException disconnected) {
			if (cancel.requested()) {
				// A cancelled write/read may unwind before its cancel channel has
				// returned. Preserve the backend receipt instead of guessing.
				stop.run();
				cancelled.await(13, TimeUnit.SECONDS);
				int result = cancelReceipt.get();
				return result >= 0 ? result : UNCONFIRMED;
			}
			return request == null ? UNCONFIRMED : -1;
		} finally {
			timeout.cancel(false);
			channel.destroy();
		}
	}
}
