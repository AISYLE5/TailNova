// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.File;

public final class ReceiveFoldersTest {
	private static final File DOWNLOADS = new File("/storage/emulated/0/Download");

	private static void expect(String saved, boolean explicit, String wanted) {
		String actual = ReceiveFolders.resolve(DOWNLOADS, saved, explicit).getPath().replace(File.separatorChar, '/');
		if (!wanted.equals(actual)) throw new AssertionError(saved + ": " + actual);
	}

	public static void main(String[] args) {
		String d = "/storage/emulated/0/Download/";
		expect("", false, d + "TailNova");
		expect(d + "Taildrop", false, d + "TailNova");
		expect(d + "tailscale", false, d + "TailNova");
		expect(d + "Taildrop", true, d + "Taildrop");
		expect(d + "family/Taildrop", false, d + "family/Taildrop");
		expect("/storage/1234-5678/Inbox", false, "/storage/1234-5678/Inbox");
		System.out.println("PASS Android receive folder preferences");
	}
}
