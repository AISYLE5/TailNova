// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

public final class ClipJobsTest {
	private static void check(boolean ok, String message) {
		if (!ok) throw new AssertionError(message);
	}

	public static void main(String[] args) throws Exception {
		ClipJobs jobs = new ClipJobs();
		CountDownLatch release = new CountDownLatch(1);
		AtomicInteger sends = new AtomicInteger();
		try {
			check("queued".equals(jobs.enqueue("one", () -> {
				try {
					if (!release.await(5, TimeUnit.SECONDS)) return 0;
					return sends.incrementAndGet();
				} catch (InterruptedException stopped) {
					Thread.currentThread().interrupt();
					return 0;
				}
			})), "enqueue");
			// The caller has its ACK while the transfer is still blocked.
			check("pending".equals(jobs.status("one")), "ACK must not wait for transfer");
			check("queued".equals(jobs.enqueue("one", () -> sends.incrementAndGet())),
					"retry must reuse the existing job");
			for (int i = 0; i < 7; i++)
				check("queued".equals(jobs.enqueue("job" + i, () -> 0)), "queue capacity");
			check("busy".equals(jobs.enqueue("overflow", () -> 0)), "bounded queue");
			check("unknown".equals(jobs.status("overflow")), "no phantom job");
			release.countDown();
			long end = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
			while ("pending".equals(jobs.status("one")) && System.nanoTime() < end) Thread.sleep(5);
			check("done 1".equals(jobs.status("one")), "job survives caller returning");
			check(sends.get() == 1, "retry must not send twice");
		} finally {
			release.countDown();
			jobs.close();
		}
		System.out.println("Module clipboard queue: PASS");
	}
}
