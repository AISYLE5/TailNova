// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;
import static com.aisyle.tailnova.TestSupport.check;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

public final class ProviderWorkTest {
	public static void main(String[] args) throws Exception {
		ProviderWork work = new ProviderWork(75);
		SendCancellation cancel = new SendCancellation();
		CountDownLatch blocked = new CountDownLatch(1), release = new CountDownLatch(1), cleaned = new CountDownLatch(1);
		try {
			work.execute(cancel, pulse -> { blocked.countDown(); release.await(); return 1; }, value -> cleaned.countDown());
			throw new AssertionError("unresponsive provider was accepted");
		} catch (SendCancellation.Cancelled expected) { check(cancel.requested(), "watchdog cancels"); }
		check(blocked.getCount() == 0, "worker started");
		try {
			work.execute(new SendCancellation(), pulse -> 2, value -> {});
			throw new AssertionError("abandoned worker must occupy slot");
		} catch (java.io.IOException expected) {}
		release.countDown();
		check(cleaned.await(2, TimeUnit.SECONDS), "late result disposed");
		int result = -1;
		for (int i = 0; i < 100 && result < 0; i++) {
			try { result = work.execute(new SendCancellation(), pulse -> 3, value -> {}); }
			catch (java.io.IOException notReady) { Thread.sleep(5); }
		}
		check(result == 3, "slot becomes available after cleanup");
		blockedCleanupKeepsSlot(false);
		blockedCleanupKeepsSlot(true);
		System.out.println("PASS ProviderWork");
	}
	private static void blockedCleanupKeepsSlot(boolean blockProvider) throws Exception {
		ProviderWork work = new ProviderWork(60_000);
		SendCancellation cancel = new SendCancellation();
		CountDownLatch registered = new CountDownLatch(1), running = new CountDownLatch(1),
				release = new CountDownLatch(1), returned = new CountDownLatch(1);
		Thread caller = new Thread(() -> {
			try {
				work.execute(cancel, pulse -> {
					try (SendCancellation.Registration hook = cancel.onCancel(() -> {
						running.countDown();
						try { release.await(); } catch (InterruptedException ignored) {}
					})) {
						registered.countDown();
						// Cover both a stuck provider and one that exits before cleanup.
						if (blockProvider) release.await();
						else running.await();
						return 1;
					}
				}, v -> {});
			} catch (Exception expected) { returned.countDown(); }
		});
		caller.start();
		check(registered.await(2, TimeUnit.SECONDS), "provider registered cancellation hook");
		cancel.request();
		try {
			check(running.await(2, TimeUnit.SECONDS), "provider cancellation hook began");
			check(returned.await(2, TimeUnit.SECONDS), "caller exits despite blocked cleanup");
			try {
				work.execute(new SendCancellation(), pulse -> 2, v -> {});
				throw new AssertionError("provider slot escaped blocked cancellation cleanup");
			} catch (java.io.IOException expected) {}
		} finally {
			release.countDown();
			caller.join(2000);
		}
	}

}
