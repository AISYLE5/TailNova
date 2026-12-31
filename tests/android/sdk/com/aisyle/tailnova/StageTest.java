// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;

public final class StageTest {
	public static void main(String[] args) throws Exception {
		for (String name : new String[]{"normal.txt", "中文.png", ".hidden", "COM10.txt", "emoji🌐.png", "a".repeat(255)})
			check(Stage.fileName(name).equals(name), name);
		for (String name : new String[]{"", ".", "..", "../file", "a/b", "a\\b", "a.", "a ", "a\u200bb", "a\u202eb", "a\ue000b", "a\u2028b", "a\u2029b",
				"CON", "Lpt1.txt", "COM1 .txt", "CONIN$", "bad\u0000file", "bad\u007ffile", "bad\u001ffile", "a:b", "a?b", "a*b", "a|b", "a<", "a>", "a\"b", "COM¹.txt", "LPT².txt", "a".repeat(256), "中".repeat(86), "\ud800"}) {
			try { Stage.fileName(name); throw new AssertionError("accepted " + name); }
			catch (IOException expected) { }
		}
		for (int length : new int[]{100, 60, 30, 0, -1}) {
			ByteArrayOutputStream out = new ByteArrayOutputStream();
			ByteArrayInputStream in = new ByteArrayInputStream(new byte[60]);
			try {
				Stage.copy(in, out, length, new byte[7], new SendCancellation(), null);
				check(length != 100 && out.size() == (length < 0 ? 60 : length), "declared range");
				check(in.available() == 60 - out.size(), "no extra read");
			} catch (java.io.EOFException expected) { check(length == 100, "short source"); }
		}
		SendCancellation cancel = new SendCancellation();
		cancel.request();
		try {
			Stage.copy(new ByteArrayInputStream(new byte[1]), new ByteArrayOutputStream(), 1, new byte[1], cancel, null);
			throw new AssertionError("cancel ignored");
		} catch (SendCancellation.Cancelled expected) { }
		check(!Stage.imageFits(4096, 4096, 32L << 20) && Stage.imageFits(1024, 1024, 64L << 20), "image heap budget");
		System.out.println("PASS Stage");
	}
}
