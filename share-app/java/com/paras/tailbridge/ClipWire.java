// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.UUID;
import javax.crypto.Cipher;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/** The entire ASCII prefix through the last separator is authenticated. */
final class ClipWire {
	static final int LIMIT = 256 * 1024;
	final String sender, recipient, id;
	final long time;
	private final String header;
	private final byte[] sealed;

	ClipWire(String data) {
		if (data.length() > 350000) throw new IllegalArgumentException();
		String[] fields = data.split("\\|", -1);
		if (fields.length != 6 || !fields[0].equals("TBCLIP2")
				|| !fields[1].matches("[0-9a-f]{32}") || !fields[2].matches("[0-9]{13}")
				|| !fields[3].matches("[0-9.]{7,15}") || !fields[4].matches("[0-9.]{7,15}"))
			throw new IllegalArgumentException();
		id = fields[1];
		time = Long.parseLong(fields[2]);
		sender = fields[3];
		recipient = fields[4];
		header = data.substring(0, data.lastIndexOf('|') + 1);
		sealed = Base64.getDecoder().decode(fields[5]);
		if (sealed.length <= 28 || sealed.length > LIMIT + 28) throw new IllegalArgumentException();
	}

	static String encode(SecretKey key, String from, String to, String text) throws Exception {
		ByteBuffer raw = StandardCharsets.UTF_8.newEncoder().encode(java.nio.CharBuffer.wrap(text));
		if (raw.remaining() == 0 || raw.remaining() > LIMIT || text.indexOf(0) >= 0)
			throw new IllegalArgumentException();
		byte[] bytes = new byte[raw.remaining()];
		raw.get(bytes);
		String prefix = "TBCLIP2|" + UUID.randomUUID().toString().replace("-", "") + "|"
				+ System.currentTimeMillis() + "|" + from + "|" + to + "|";
		Cipher aes = Cipher.getInstance("AES/GCM/NoPadding");
		aes.init(Cipher.ENCRYPT_MODE, key);
		aes.updateAAD(prefix.getBytes(StandardCharsets.US_ASCII));
		byte[] body = aes.doFinal(bytes);
		if (aes.getIV().length != 12) throw new IllegalStateException();
		return prefix + Base64.getEncoder().encodeToString(
				ByteBuffer.allocate(12 + body.length).put(aes.getIV()).put(body).array());
	}

	boolean fresh(long last, long now) {
		return time > last && time >= now - 120000 && time <= now + 15000;
	}

	String open(SecretKey key, String local) throws Exception {
		if (!recipient.equals(local))
			throw new IllegalArgumentException();
		Cipher aes = Cipher.getInstance("AES/GCM/NoPadding");
		aes.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(128, sealed, 0, 12));
		aes.updateAAD(header.getBytes(StandardCharsets.US_ASCII));
		byte[] plain = aes.doFinal(sealed, 12, sealed.length - 12);
		String text = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(plain)).toString();
		if (text.indexOf(0) >= 0) throw new IllegalArgumentException();
		return text;
	}
}
