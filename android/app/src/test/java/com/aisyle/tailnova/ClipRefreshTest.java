// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

import java.util.ArrayDeque;

public class ClipRefreshTest implements ClipRefresh.Platform {
	private final ArrayDeque<Runnable> tasks = new ArrayDeque<>();
	private final ClipRefresh refresh = new ClipRefresh(this);
	private long now, lockDelay, scheduled;
	private boolean owner = true, locked = true;
	private int writes;
	private String value, marker;

	public long now() { return now; }
	public boolean owner() { return owner; }
	public boolean locked() { now += lockDelay; return locked; }
	public void schedule(Runnable task, long delay) { scheduled = delay; tasks.add(task); }
	public boolean put(String text, String token, String expected, long deadline) {
		if (expected != null && !expected.equals(marker)) return false;
		writes++;
		value = text;
		marker = token;
		return true;
	}
	private void expect(int count, String text) {
		check(writes == count && text.equals(value),
				"unexpected clipboard state: writes=" + writes + " value=" + value);
	}
	private void initial() throws Exception { refresh.write("a", "one", 120000, () -> true); }
	private void unlock() {
		locked = false;
		while (!tasks.isEmpty()) tasks.remove().run();
	}
	public static void main(String[] args) throws Exception {
		for (long ttl : new long[]{-100, 0, 10}) {
			ClipRefreshTest expired = new ClipRefreshTest();
			expired.initial();
			expired.lockDelay = 20;
			check(!expired.refresh.write("late", "two", ttl, () -> true), "expired write accepted: " + ttl);
			expired.expect(1, "a");
			expired.unlock();
			expired.expect(2, "a");
		}
		ClipRefreshTest idle = new ClipRefreshTest();
		idle.initial();
		int polls = 0;
		while (!idle.tasks.isEmpty()) {
			check(++polls <= 42 && idle.scheduled <= 3000, "poll backoff is not bounded");
			idle.now += idle.scheduled;
			idle.tasks.remove().run();
		}
		check(idle.now == 120000, "refresh deadline");
		idle.expect(1, "a");
		ClipRefreshTest normal = new ClipRefreshTest();
		normal.initial();
		normal.expect(1, "a");
		normal.tasks.remove().run();
		normal.expect(1, "a");
		normal.unlock();
		normal.expect(2, "a");
		check(normal.marker == null, "marker must be cleared after the rewrite");
		normal.initial();
		normal.unlock();
		normal.expect(3, "a");

		ClipRefreshTest local = new ClipRefreshTest();
		local.initial();
		local.put("local", null, null, Long.MAX_VALUE);
		local.unlock();
		local.expect(2, "local");

		ClipRefreshTest newer = new ClipRefreshTest();
		newer.initial();
		newer.refresh.write("b", "two", 120000, () -> true);
		newer.unlock();
		newer.expect(3, "b");

		ClipRefreshTest concurrent = new ClipRefreshTest();
		concurrent.refresh.write("a", "one", 120000, () -> {
			concurrent.refresh.write("b", "two", 120000, () -> true);
			return true;
		});
		concurrent.unlock();
		concurrent.expect(2, "b");

		for (int i = 0; i < 5; i++) {
			ClipRefreshTest denied = new ClipRefreshTest();
			int mode = i;
			denied.refresh.write("a", "one", 1000, () -> {
				if (mode == 3) throw new Exception();
				if (mode == 4) denied.now = 1000;
				return mode != 2;
			});
			if (mode == 0) denied.now = 1000;
			if (mode == 1) denied.owner = false;
			denied.unlock();
			denied.expect(1, "a");
		}
		System.out.println("PASS ClipRefresh");
	}
}
