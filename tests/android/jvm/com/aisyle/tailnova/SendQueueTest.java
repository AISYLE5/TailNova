// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

public final class SendQueueTest {
	public static void main(String[] args) {
		SendQueue q = new SendQueue();
		check(q.reserve("a", SendQueue.FILE, 10, SendQueue.MAX_BYTES / 2), "file admission");
		check(q.reserve("b", SendQueue.FILE, 10, 1024), "queued file");
		check(q.reserve("c", SendQueue.TEXT, 12, SendQueue.MAX_BYTES / 2 - 1024), "independent text");
		check(!q.reserve("d", SendQueue.TEXT, 1, 0), "shared recipient budget");
		check(!q.reserve("c", SendQueue.TEXT, 1, 1), "duplicate job ID");
		q.ready("b"); q.ready("c");
		check(q.take(SendQueue.FILE) == null, "file FIFO waits for first grant");
		check(q.take(SendQueue.TEXT).equals("c"), "text starts independently");
		q.ready("a");
		check(q.take(SendQueue.FILE).equals("a"), "first file starts");
		check(q.take(SendQueue.FILE) == null && q.take(SendQueue.TEXT) == null, "one running per lane");
		check(!q.reserve("d", SendQueue.FILE, 1, 1), "running work remains charged");
		q.finish("a");
		check(q.take(SendQueue.FILE).equals("b"), "second file starts");
		q.finish("b"); q.finish("c"); q.finish("c");
		check(q.reserve("reset", SendQueue.FILE, SendQueue.MAX_RECIPIENTS, SendQueue.MAX_BYTES), "release once");
		q.finish("reset");
		check(!q.reserve("x", SendQueue.FILE, 1, SendQueue.MAX_BYTES + 1), "oversize admission");
		check(!q.reserve("x", SendQueue.FILE, 0, 0), "zero recipient job");
		check(SendQueue.validFiles(2048, 512L * 1024), "URI count and Binder metadata limits");
		check(!SendQueue.validFiles(2049, 0) && !SendQueue.validFiles(1, 512L * 1024 + 1), "URI limits");
		Object draft = new Object();
		check(q.reserveAux(draft, SendQueue.MAX_BYTES - 1), "image draft reserves shared budget");
		check(!q.reserve("x", SendQueue.TEXT, 1, 2), "draft blocks excessive job");
		check(q.resizeAux(draft, 20) && q.reserve("x", SendQueue.TEXT, 1, SendQueue.MAX_BYTES - 20), "resize reservation");
		q.releaseAux(draft); q.releaseAux(draft); q.finish("x");
		check(q.reserve("reuse", SendQueue.TEXT, SendQueue.MAX_RECIPIENTS, SendQueue.MAX_BYTES), "auxiliary reservation releases once");
		System.out.println("PASS SendQueue");
	}
}
