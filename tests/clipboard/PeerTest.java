// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.util.List;

public class PeerTest {
	private static Api.Peer pc(String id, String ip, boolean online) {
		return new Api.Peer(id, "DESKTOP", ip, "windows", false, online, "", false, "", false, "", "idle");
	}

	public static void main(String[] args) {
		Api.Peer first = pc("a", "100.64.0.1", true);
		Api.Peer second = pc("b", "100.64.0.2", true);
		if (Api.resolve(List.of(first, second), "a") != first) throw new AssertionError();
		Api.Peer moved = pc("a", "100.64.0.3", true);
		if (Api.resolve(List.of(second, moved), "a") != moved) throw new AssertionError();
		for (String id : List.of("", "DESKTOP", "100.64.0.1", "a")) {
			try {
				Api.resolve(List.of(pc("a", first.ip, false), second), id);
				throw new AssertionError("Unexpected fallback for " + id);
			} catch (IllegalStateException expected) { }
		}
		System.out.println("Android peer selection: PASS");
	}
}
