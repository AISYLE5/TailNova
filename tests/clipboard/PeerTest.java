// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.util.List;

public class PeerTest {
	private static Api.Peer windows(String id, String ip, boolean online) {
		return new Api.Peer(id, "DESKTOP", ip, "windows", online, "", "", "idle");
	}

	private static void expectBudget(long sent, long expected) {
		long actual = Api.sendBudgetMs(sent);
		if (actual != expected) {
			throw new AssertionError("sendBudgetMs(" + sent + ") = " + actual + ", expected " + expected);
		}
	}

	public static void main(String[] args) {
		expectBudget(40_000_000L, 330_000L);
		expectBudget(40_000_001L, 730_000L);
		expectBudget(1_000_000_000L, 10_330_000L);
		expectBudget(Long.MAX_VALUE, 14_430_000L);

		Api.Peer first = windows("a", "100.64.0.1", true);
		Api.Peer second = windows("b", "100.64.0.2", true);
		if (Api.resolve(List.of(first, second), "a") != first) {
			throw new AssertionError("Resolve by node ID failed");
		}

		Api.Peer moved = windows("a", "100.64.0.3", true);
		if (Api.resolve(List.of(second, moved), "a") != moved) {
			throw new AssertionError("Resolve by address failed");
		}

		Api.Peer offline = windows("a", first.ip, false);
		for (String id : List.of("", "DESKTOP", "100.64.0.1", "a")) {
			try {
				Api.resolve(List.of(offline, second), id);
				throw new AssertionError("Unexpected fallback for " + id);
			} catch (IllegalStateException expected) {
				// Expected: an offline target must not silently fall back.
			}
		}

		System.out.println("Android peer selection: PASS");
	}
}
