// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.File;

final class ReceiveFolders {
	static final String DEFAULT_NAME = "TailNova";

	private ReceiveFolders() {}

	static File resolve(File downloads, String saved, boolean explicit) {
		if (saved != null && saved.startsWith("/") && (explicit || !wasOldDefault(downloads, saved))) {
			return new File(saved);
		}
		return new File(downloads, DEFAULT_NAME);
	}

	static boolean wasOldDefault(File downloads, String path) {
		if (path == null || path.isEmpty()) return false;
		File folder = new File(path);
		return downloads.equals(folder.getParentFile())
				&& ("Taildrop".equalsIgnoreCase(folder.getName())
				|| "tailscale".equalsIgnoreCase(folder.getName()));
	}
}
