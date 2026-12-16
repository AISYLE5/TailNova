package com.paras.tailbridge;

import javax.crypto.spec.SecretKeySpec;
import java.nio.file.*;
import java.util.Base64;

public class Interop {
	public static void main(String[] args) throws Exception {
		Path dir = Path.of(args[0]);
		SecretKeySpec key = new SecretKeySpec(Base64.getDecoder().decode(Files.readString(dir.resolve("key"))), "AES");
		if (args.length == 2) {
			java.security.PrivateKey privateKey = java.security.KeyFactory.getInstance("RSA")
					.generatePrivate(new java.security.spec.PKCS8EncodedKeySpec(Files.readAllBytes(dir.resolve("privateJava"))));
			ClipWire reply = new ClipWire(Files.readString(dir.resolve("reply")));
			if (!java.util.Arrays.equals(reply.unwrap(new java.security.KeyPair(null, privateKey)), key.getEncoded()))
				throw new AssertionError();
			System.out.println("RSA-OAEP both directions: PASS");
			return;
		}
		ClipWire ask = new ClipWire(Files.readString(dir.resolve("ask")));
		ClipWire.History history = new ClipWire.History();
		history.delivered("A", ask.time + 10000);
		if (!history.accepts("B", ask, ask.time) || history.accepts("A", ask, ask.time))
			throw new AssertionError("Per-device ordering");
		if (ask.control == null || ask.dataId != null) throw new AssertionError();
		String id = ClipWire.newId();
		String from = "100.64.0.1", to = "100.64.0.2";
		java.security.KeyPair pair = ClipWire.ephemeral();
		Files.write(dir.resolve("privateJava"), pair.getPrivate().getEncoded());
		Files.writeString(dir.resolve("askJava"), ClipWire.request(id, from, to, pair));
		String challenge = ask.reply(id, key.getEncoded());
		Files.writeString(dir.resolve("replyJava"), challenge);
		Files.writeString(dir.resolve("proof"), ClipWire.encode(key, from, to, "test", id));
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
