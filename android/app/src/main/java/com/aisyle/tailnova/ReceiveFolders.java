// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.File;

final class ReceiveFolders {
	static final String DEFAULT_NAME = "TailNova";

	private ReceiveFolders() {}

	static File resolve(File downloads, String saved) {
		return saved != null && saved.startsWith("/storage/")
				? new File(saved) : new File(downloads, DEFAULT_NAME);
	}
}
