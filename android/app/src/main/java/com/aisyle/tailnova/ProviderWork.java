// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.IOException;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

/** A provider may ignore CancellationSignal and close(). Never let it hold
 * the send coordinator or spawn an unbounded number of abandoned workers. */
final class ProviderWork {
	private static final ProviderWork shared = new ProviderWork(300_000), image = new ProviderWork(300_000);
	private final long idleNanos;
	private boolean occupied;
	ProviderWork(long idleMs) { idleNanos = TimeUnit.MILLISECONDS.toNanos(idleMs); }

	interface Operation<T> { T run(Runnable pulse) throws Exception; }
	static <T> T run(SendCancellation cancel, Operation<T> operation, Consumer<T> discard) throws Exception {
		return shared.execute(cancel, operation, discard);
	}
	static <T> T runImage(SendCancellation cancel, Operation<T> operation, Consumer<T> discard) throws Exception {
		return image.execute(cancel, operation, discard);
	}

	<T> T execute(SendCancellation cancel, Operation<T> operation, Consumer<T> discard) throws Exception {
		final class Result {
			long last = System.nanoTime();
			boolean complete, abandoned;
			T value;
			Throwable error;
		}
		cancel.check();
		Result result = new Result();
		synchronized (this) {
			if (occupied) throw new IOException("content provider busy");
			occupied = true;
		}
		try {
			Thread worker = new Thread(() -> {
				T value = null;
				Throwable failure = null;
				try {
					value = operation.run(() -> {
						synchronized (cancel) { result.last = System.nanoTime(); }
					});
				} catch (Throwable e) { failure = e; }
				try {
					synchronized (cancel) {
						if (result.abandoned || cancel.requested()) {
							result.abandoned = true;
							// Clean up an eventual late result outside the waiter.
						} else {
							result.value = value; result.error = failure; value = null;
							synchronized (this) { occupied = false; }
						}
						result.complete = true;
						cancel.notifyAll();
					}
					if (value != null) discard.accept(value);
				} finally {
					if (result.abandoned) { cancel.awaitCleanup(); synchronized (this) { occupied = false; } }
				}
			}, "tailnova-provider");
			worker.setDaemon(true);
			worker.start();
		} catch (Throwable e) {
			synchronized (this) { occupied = false; }
			throw e;
		}
		// Both completion and cancellation signal this monitor. A pulse only
		// extends the deadline, so it need not wake the coordinator.
		synchronized (cancel) {
			try {
				while (!result.complete && !cancel.requested()) {
					long left = idleNanos - (System.nanoTime() - result.last);
					if (left <= 0) break;
					TimeUnit.NANOSECONDS.timedWait(cancel, left);
				}
			} catch (InterruptedException e) { Thread.currentThread().interrupt(); }
			if (result.complete) {
				if (result.abandoned) throw new SendCancellation.Cancelled(true);
				if (result.error instanceof Exception) throw (Exception) result.error;
				if (result.error != null) throw new IOException("content provider failure", result.error);
				return result.value;
			}
			result.abandoned = true;
			cancel.request();
		}
		// A direct stream may already have sent bytes, so never claim a
		// definite failure and never replay a timed-out/provider-cancelled job.
		throw new SendCancellation.Cancelled(true);
	}
}
