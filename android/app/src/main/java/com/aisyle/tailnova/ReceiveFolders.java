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

	/** Native ExternalStorageProvider document ID, without reading the filesystem. */
	static String documentId(String path, String primary) {
		if (path == null || primary == null || !path.startsWith("/storage/")
				|| path.indexOf(0) >= 0 || path.indexOf('\n') >= 0 || path.indexOf('\r') >= 0)
			return null;
		for (String component : path.substring(1).split("/", -1))
			if (component.isEmpty() || component.equals(".") || component.equals("..")) return null;
		if (path.equals(primary)) return "primary:";
		if (path.startsWith(primary + "/")) return "primary:" + path.substring(primary.length() + 1);
		String rest = path.substring("/storage/".length());
		int slash = rest.indexOf('/');
		String volume = slash < 0 ? rest : rest.substring(0, slash);
		// A different emulated Android user is not a removable volume.
		if (!volume.matches("[A-Za-z0-9_-]+") || volume.equals("emulated") || volume.equals("self"))
			return null;
		return volume + ":" + (slash < 0 ? "" : rest.substring(slash + 1));
	}
}
