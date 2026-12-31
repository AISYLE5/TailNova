// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;

/** Sequential text sends, one independent receipt per selected recipient. */
final class ClipBatch {
	private ClipBatch() {}

	static final class Target {
		final String id, label;
		final boolean eligible;
		Target(String id, String label, boolean eligible) {
			this.id = id;
			this.label = label;
			this.eligible = eligible;
		}
	}

	enum Reason { UNAVAILABLE, REJECTED, BUSY, ERROR, UNCONFIRMED, NOT_SENT }

	static final class Problem {
		final Target target;
		final Reason reason;
		final Exception error;
		Problem(Target target, Reason reason, Exception error) {
			this.target = target;
			this.reason = reason;
			this.error = error;
		}
	}

	static final class Result {
		final int total;
		int written, accepted, failed, uncertain;
		boolean cancelled;
		final List<Problem> problems = new ArrayList<>();
		Result(int total) { this.total = total; }
		int confirmed() { return written + accepted; }
		int notSent() { return total - confirmed() - failed - uncertain; }
		boolean success() { return total > 0 && confirmed() == total; }
		private void problem(Target target, Reason reason, Exception error) {
			if (reason == Reason.UNCONFIRMED) uncertain++;
			else if (reason != Reason.NOT_SENT) failed++;
			problems.add(new Problem(target, reason, error));
		}
	}

	@FunctionalInterface
	interface Sender {
		int send(Target target, Runnable queued) throws Exception;
	}

	@FunctionalInterface
	interface Progress {
		void update(Target target, int index, int total, int confirmed, boolean queued);
	}

	static List<Target> distinct(List<Target> selected) {
		LinkedHashMap<String, Target> unique = new LinkedHashMap<>();
		for (Target target : selected) unique.putIfAbsent(target.id, target);
		return new ArrayList<>(unique.values());
	}

	static Result send(List<Target> selected, SendCancellation cancel, Sender sender, Progress progress) {
		List<Target> targets = distinct(selected);
		Result result = new Result(targets.size());
		int i = 0;
		for (; i < targets.size(); i++) {
			if (cancel.requested()) break;
			Target target = targets.get(i);
			int index = i, confirmed = result.confirmed();
			progress.update(target, index, result.total, confirmed, false);
			if (!target.eligible) {
				result.problem(target, Reason.UNAVAILABLE, null);
				continue;
			}
			try {
				// Do not queue another peer until this one has a final receipt.
				int receipt = sender.send(target, () -> progress.update(target, index, result.total, confirmed, true));
				if (receipt == ClipSubmit.WRITTEN) result.written++;
				else if (receipt == ClipSubmit.ACCEPTED) result.accepted++;
				else if (receipt == ClipSubmit.CANCELLED) {
					result.cancelled = true;
					if (cancel.requested()) break;
					result.problem(target, Reason.NOT_SENT, null);
				}
				else if (receipt == ClipSubmit.REJECTED) result.problem(target, Reason.REJECTED, null);
				// Older native failed receipts do not prove the body never reached
				// the peer; treat an absent confirmation conservatively.
				else result.problem(target, Reason.UNCONFIRMED, null);
			} catch (ClipSubmit.Busy busy) {
				result.problem(target, Reason.BUSY, busy);
			} catch (Exception failure) {
				result.problem(target, cancel.requested() ? Reason.UNCONFIRMED : Reason.ERROR, failure);
			}
		}
		result.cancelled |= cancel.requested();
		for (; i < targets.size(); i++) result.problem(targets.get(i), Reason.NOT_SENT, null);
		return result;
	}
}
