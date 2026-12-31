// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;
import java.util.List;

public class PeerTest {
	private static Api.Peer windows(String id, String key, String ip, boolean online, boolean file, boolean text) {
		return new Api.Peer(id, key, "DESKTOP", ip, "windows", online, file, text, "");
	}

	public static void main(String[] args) {
		check(Api.validStatusProtocol(true, "TailNova-ABI-1", 1) && Api.validStatusProtocol(false, "TailNova-ABI-1", 1),
				"both running and stopped ABI1 status");
		check(!Api.validStatusProtocol(null, "TailNova-ABI-1", 1) && !Api.validStatusProtocol("true", "TailNova-ABI-1", 1)
				&& !Api.validStatusProtocol(true, "TailNova-ABI-4", 4) && !Api.validStatusProtocol(true, "TailNova-ABI-1", 4)
				&& !Api.validStatusProtocol(true, "TailNova-ABI-1", null) && !Api.validStatusProtocol(true, "TailNova-ABI-1", "1"),
				"reject missing, malformed or old status protocol fields");
		Api.Peer first = windows("a", "1:a", "100.64.0.1", true, true, false);
		Api.Peer second = windows("b", "2:b", "100.64.0.2", true, false, true);
		check(Api.peerIndex(List.of(first, second)).get("1:a") == first, "file peer indexed by owner:node");
		check(Api.peerIndex(List.of(first, second)).get("2:b") == second, "text peer indexed separately");
		Api.Peer moved = windows("a", "1:a", "100.64.0.3", true, true, false);
		check(Api.peerIndex(List.of(second, moved)).get("1:a") == moved, "identity survives address change");
		Api.Peer offline = windows("a", "1:a", first.ip, false, true, true);
		for (String key : List.of("", "a", "DESKTOP", first.ip, "9:a"))
			check(!Api.peerIndex(List.of(offline, second)).containsKey(key), "unexpected fallback for " + key);
		check(!offline.file && !offline.text, "offline capabilities fail closed");
		Api.Peer invalid = windows("a", "1:other", first.ip, true, true, true);
		check(invalid.key.isEmpty() && !invalid.file && !invalid.text, "mismatching node key fails closed");
		check(!Api.peerIndex(List.of(first, moved, first)).containsKey("1:a"), "duplicate identity excluded");
		check(Api.peerIndex(List.of(invalid)).isEmpty(), "invalid identity excluded");
		System.out.println("PASS PeerTest");
	}
}
