// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;

public final class StageTest {
	public static void main(String[] args) throws Exception {
		for (String name : new String[]{"normal.txt", "中文.png", ".hidden", "COM10.txt"})
			check(Stage.zipLeaf(name).equals(name), name);
		for (String name : new String[]{"", ".", "..", "../file", "a/b", "a\\b", "a.", "a ",
				"CON", "Lpt1.txt", "COM1 .txt", "CONIN$", "bad\u0000file"}) {
			try { Stage.zipLeaf(name); throw new AssertionError("accepted " + name); }
			catch (IOException expected) { }
		}
		File file = Files.createTempFile("tailnova-stage-", ".part").toFile();
		try {
			Stage.retain(file);
			check(Stage.busy(file), "retained while active");
			Stage.discard(file);
			check(!Stage.busy(file) && !file.exists(), "release and delete");
		} finally { Stage.discard(file); }
		System.out.println("PASS Stage");
	}
}
