package com.paras.tailbridge;

import javax.crypto.spec.SecretKeySpec;
import java.nio.file.*;
import java.util.Base64;

public class Interop {
	public static void main(String[] args) throws Exception {
		Path dir = Path.of(args[0]);
		SecretKeySpec key = new SecretKeySpec(Base64.getDecoder().decode(Files.readString(dir.resolve("key"))), "AES");
		for (int i = 0; i < 3; ++i) {
			String raw = Files.readString(dir.resolve("win" + i));
			ClipWire clip = new ClipWire(raw);
			String text = clip.open(key, "100.64.0.1");
			if (!text.equals(Files.readString(dir.resolve("text" + i)))) throw new AssertionError();
			if (!clip.fresh(0, clip.time) || clip.fresh(clip.time, clip.time)
					|| clip.fresh(0, clip.time + 120001) || clip.fresh(0, clip.time - 15001))
				throw new AssertionError();
			try {
				new ClipWire(raw.replace("100.64.0.2", "100.64.0.3")).open(key, "100.64.0.1");
				throw new AssertionError("forged sender");
			} catch (java.security.GeneralSecurityException expected) {}
			Files.writeString(dir.resolve("android" + i),
					ClipWire.encode(key, "100.64.0.1", "100.64.0.2", text));
		}
		for (String text : new String[]{"", "a\u0000b", "x".repeat(262145)}) {
			try {
				ClipWire.encode(key, "100.64.0.1", "100.64.0.2", text);
				throw new AssertionError("invalid text");
			} catch (IllegalArgumentException expected) {}
		}
	}
}
