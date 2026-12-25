// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.io.File;

public final class ReceiveFoldersTest {
	private static final File DOWNLOADS = new File("/storage/emulated/0/Download");

	private static void expect(String saved, String wanted) {
		String actual = ReceiveFolders.resolve(DOWNLOADS, saved).getPath().replace(File.separatorChar, '/');
		if (!wanted.equals(actual)) throw new AssertionError(saved + ": " + actual);
	}

	public static void main(String[] args) {
		String d = "/storage/emulated/0/Download/";
		expect(null, d + "TailNova");
		expect("", d + "TailNova");
		expect("/data/local", d + "TailNova");
		expect(d + "Taildrop", d + "Taildrop");
		expect(d + "tailscale", d + "tailscale");
		expect(d + "family/Taildrop", d + "family/Taildrop");
		expect("/storage/1234-5678/Inbox", "/storage/1234-5678/Inbox");
		System.out.println("PASS Android receive folder preferences");
	}
}
