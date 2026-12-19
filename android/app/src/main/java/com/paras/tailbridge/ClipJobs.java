// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.TimeUnit;

/** Owned by the module process. Closing the submitter's IPC cannot cancel a job. */
final class ClipJobs {
	private static final int MAX_JOBS = 8;
	private static final int MAX_HISTORY = 64;
	private static final long HISTORY_MS = TimeUnit.MINUTES.toMillis(10);

	private static final class Job {
		int result = -1;
		long finished;
	}
	interface Work { int run(); }

	private final Map<String, Job> jobs = new LinkedHashMap<>();
	private final ThreadPoolExecutor worker = new ThreadPoolExecutor(1, 1, 0,
			TimeUnit.SECONDS, new ArrayBlockingQueue<>(MAX_JOBS - 1));

	synchronized String enqueue(String id, Work work) {
		prune();
		if (jobs.containsKey(id)) return "queued";
		if (jobs.values().stream().filter(j -> j.result < 0).count() >= MAX_JOBS) return "busy";
		Job job = new Job();
		jobs.put(id, job);
		try {
			worker.execute(() -> {
				int result = 0;
				try {
					result = work.run();
				} finally {
					synchronized (this) {
						job.finished = System.nanoTime();
						job.result = result;
					}
				}
			});
		} catch (RejectedExecutionException saturated) {
			jobs.remove(id);
			return "busy";
		}
		return "queued";
	}

	synchronized String status(String id) {
		prune();
		Job job = jobs.get(id);
		return job == null ? "unknown" : job.result < 0 ? "pending" : "done " + job.result;
	}

	synchronized boolean active() {
		return jobs.values().stream().anyMatch(job -> job.result < 0);
	}

	private void prune() {
		long now = System.nanoTime();
		Iterator<Job> it = jobs.values().iterator();
		while (it.hasNext()) {
			Job job = it.next();
			if (job.result >= 0 && (jobs.size() >= MAX_HISTORY
					|| now - job.finished >= TimeUnit.MILLISECONDS.toNanos(HISTORY_MS))) it.remove();
		}
	}

	void close() { worker.shutdownNow(); }
}
