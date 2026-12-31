// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

/** Dependency-free assertions shared by the plain JVM tests. */
final class TestSupport {
	private TestSupport() {}

	static void check(boolean ok, String message) {
		if (!ok) throw new AssertionError(message);
	}
}
