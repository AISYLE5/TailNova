// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.util.LinkedHashMap;
import java.util.Map;

/** Shared admission budget and two independent FIFO lanes. Tickets and auxiliary preparation reservations are synchronized. */
final class SendQueue {
	static final SendQueue SHARED = new SendQueue();
	static final int FILE = 0, TEXT = 1, MAX_RECIPIENTS = 32, MAX_FILES = 2048;
	static final long MAX_BYTES = 128L * 1024 * 1024;
	// Reserve substantial headroom below Android Binder's shared 1 MiB limit.
	static final long MAX_GRANT_BYTES = 512L * 1024;

	private static final class Ticket {
		final int lane, recipients;
		final long bytes;
		boolean ready, running;
		Ticket(int lane, int recipients, long bytes) {
			this.lane = lane; this.recipients = recipients; this.bytes = bytes;
		}
	}

	private final Map<String, Ticket> tickets = new LinkedHashMap<>();
	private final Map<Object, Long> auxiliary = new LinkedHashMap<>();
	private int recipients;
	private long bytes;

	synchronized boolean reserve(String id, int lane, int count, long cost) {
		if (tickets.containsKey(id) || (lane != FILE && lane != TEXT) || count < 1
				|| count > MAX_RECIPIENTS - recipients || cost < 0 || cost > MAX_BYTES - bytes) return false;
		tickets.put(id, new Ticket(lane, count, cost));
		recipients += count;
		bytes += cost;
		return true;
	}

	synchronized void ready(String id) {
		Ticket t = tickets.get(id);
		if (t != null) t.ready = true;
	}

	synchronized String take(int lane) {
		for (Ticket t : tickets.values()) if (t.lane == lane && t.running) return null;
		for (Map.Entry<String, Ticket> e : tickets.entrySet()) {
			Ticket t = e.getValue();
			if (t.lane != lane) continue;
			if (!t.ready) return null; // Do not overtake a pending grant/start Intent.
			t.running = true;
			return e.getKey();
		}
		return null;
	}

	synchronized boolean running(String id) {
		Ticket t = tickets.get(id);
		return t != null && t.running;
	}

	synchronized void finish(String id) {
		Ticket t = tickets.remove(id);
		if (t == null) return;
		recipients -= t.recipients;
		bytes -= t.bytes;
	}

	// Image drafts and temporary decode buffers are charged to the very same
	// budget even before there is a target, and remain charged until discarded.
	synchronized boolean reserveAux(Object id, long cost) {
		if (auxiliary.containsKey(id) || cost < 0 || cost > MAX_BYTES - bytes) return false;
		auxiliary.put(id, cost); bytes += cost; return true;
	}
	synchronized boolean resizeAux(Object id, long cost) {
		Long previous = auxiliary.get(id);
		if (previous == null || cost < 0 || cost > MAX_BYTES - bytes + previous) return false;
		auxiliary.put(id, cost); bytes += cost - previous; return true;
	}
	synchronized void releaseAux(Object id) {
		Long previous = auxiliary.remove(id);
		if (previous != null) bytes -= previous;
	}
	synchronized boolean hasAux(Object id) { return auxiliary.containsKey(id); }

	static boolean validFiles(int count, long grantBytes) {
		return count > 0 && count <= MAX_FILES && grantBytes >= 0 && grantBytes <= MAX_GRANT_BYTES;
	}

	synchronized int size() { return tickets.size(); }
	synchronized boolean fits(int count, long cost) {
		return count > 0 && count <= MAX_RECIPIENTS - recipients && cost >= 0 && cost <= MAX_BYTES - bytes;
	}
}
