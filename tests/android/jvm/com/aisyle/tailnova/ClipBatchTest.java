// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;
import java.util.ArrayList;
import java.util.List;

public final class ClipBatchTest {
	private static ClipBatch.Target target(String id, boolean eligible) {
		return new ClipBatch.Target(id, id, eligible);
	}

	public static void main(String[] args) {
		List<ClipBatch.Target> peers = List.of(target("a", true), target("b", true), target("a", true));
		List<String> sent = new ArrayList<>();
		ClipBatch.Result all = ClipBatch.send(peers, new SendCancellation(), (peer, queued) -> {
			sent.add(peer.id);
			queued.run();
			return peer.id.equals("a") ? ClipSubmit.WRITTEN : ClipSubmit.ACCEPTED;
		}, (p, i, total, confirmed, queued) -> {});
		check(sent.equals(List.of("a", "b")), "each selected ID once, in order");
		check(all.total == 2 && all.written == 1 && all.accepted == 1 && all.success(), "distinct positive receipts");

		ClipBatch.Result mixed = ClipBatch.send(List.of(target("unsupported", false), target("busy", true),
				target("unknown", true), target("rejected", true), target("ok", true)), new SendCancellation(),
				(peer, queued) -> {
					switch (peer.id) {
						case "unsupported": throw new AssertionError("ineligible peer not submitted");
						case "busy": throw new ClipSubmit.Busy();
						case "unknown": return ClipSubmit.FAILED;
						case "rejected": return ClipSubmit.REJECTED;
						default: return ClipSubmit.ACCEPTED;
					}
				}, (p, i, total, confirmed, queued) -> {});
		check(mixed.confirmed() == 1 && mixed.failed == 3 && mixed.uncertain == 1
				&& mixed.notSent() == 0 && !mixed.success(), "independent failures do not block remaining peers");
		check(mixed.problems.get(0).reason == ClipBatch.Reason.UNAVAILABLE
				&& mixed.problems.get(2).reason == ClipBatch.Reason.UNCONFIRMED, "report reasons accurately");

		SendCancellation cancel = new SendCancellation();
		sent.clear();
		ClipBatch.Result stopped = ClipBatch.send(List.of(target("a", true), target("b", true), target("c", true)), cancel,
				(peer, queued) -> {
					sent.add(peer.id);
					if (peer.id.equals("a")) return ClipSubmit.WRITTEN;
					cancel.request();
					return ClipSubmit.UNCONFIRMED;
				}, (p, i, total, confirmed, queued) -> {});
		check(sent.equals(List.of("a", "b")), "cancel does not start another recipient");
		check(stopped.cancelled && stopped.confirmed() == 1 && stopped.uncertain == 1
				&& stopped.notSent() == 1, "cancel preserves delivered and uncertain counts");
		ClipBatch.Result independent = ClipBatch.send(List.of(target("first", true), target("second", true)),
				new SendCancellation(), (peer, queued) -> peer.id.equals("first") ? ClipSubmit.CANCELLED : ClipSubmit.WRITTEN,
				(peer, index, total, confirmed, queued) -> {});
		check(independent.confirmed() == 1 && independent.notSent() == 1, "per-target cancel does not stop batch");
		System.out.println("PASS ClipBatch");
	}
}
