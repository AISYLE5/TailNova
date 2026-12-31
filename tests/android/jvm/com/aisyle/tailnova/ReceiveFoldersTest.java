// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

public final class ReceiveFoldersTest {
	public static void main(String[] args) {
		String primary = "/storage/emulated/0";
		String[][] ids = {
			{primary + "/Download/TailNova", "primary:Download/TailNova"},
			{primary + "/Download/文件 100%/A#B", "primary:Download/文件 100%/A#B"},
			{primary, "primary:"},
			{"/storage/1234-5678/Inbox", "1234-5678:Inbox"},
			{"/storage/1234-5678", "1234-5678:"},
			{"/storage/emulated/10/Download", null},
			{"/storage/self/primary/Download", null},
			{"/storage/emulated/0/Download/../Documents", null},
			{"/data/adb/tailscale", null},
			{"/storage/1234-5678//Inbox", null}
		};
		for (String[] pair : ids) {
			String actual = ReceiveFolders.documentId(pair[0], primary);
			if (!java.util.Objects.equals(actual, pair[1])) throw new AssertionError(pair[0] + ": " + actual);
		}
		System.out.println("PASS Android receive folder preferences and native document IDs");
	}
}
