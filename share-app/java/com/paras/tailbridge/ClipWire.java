// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.UUID;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.KeyFactory;
import java.security.Key;
import java.security.interfaces.RSAPublicKey;
import java.security.spec.RSAPublicKeySpec;
import java.security.spec.MGF1ParameterSpec;
import java.math.BigInteger;
import javax.crypto.spec.OAEPParameterSpec;
import javax.crypto.spec.PSource;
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
	final byte[] control;
	final String dataId;

	static String newId() { return UUID.randomUUID().toString().replace("-", ""); }

	// The sender discards its private key after this transfer. Taildrop may
	// leave control files on shared storage, so wrap the receiver's challenge.
	static KeyPair ephemeral() throws Exception {
		KeyPairGenerator generator = KeyPairGenerator.getInstance("RSA");
		generator.initialize(2048);
		return generator.generateKeyPair();
	}

	static String request(String id, String from, String to, KeyPair pair) {
		byte[] modulus = ((RSAPublicKey) pair.getPublic()).getModulus().toByteArray();
		return header(id, from, to) + "ASK:" + Base64.getEncoder().encodeToString(
				java.util.Arrays.copyOfRange(modulus, modulus.length - 256, modulus.length));
	}

	private static String header(String id, String from, String to) {
		return "TBCLIP2|" + id + "|" + System.currentTimeMillis() + "|" + from + "|" + to + "|";
	}

	private static byte[] wrap(int mode, Key key, byte[] input) throws Exception {
		Cipher rsa = Cipher.getInstance("RSA/ECB/OAEPPadding");
		rsa.init(mode, key, new OAEPParameterSpec("SHA-256", "MGF1",
				MGF1ParameterSpec.SHA256, PSource.PSpecified.DEFAULT));
		return rsa.doFinal(input);
	}

	String reply(String nextId, byte[] secret) throws Exception {
		if (control == null || dataId != null || control[0] >= 0 || (control[255] & 1) == 0)
			throw new IllegalArgumentException();
		Key key = KeyFactory.getInstance("RSA").generatePublic(
				new RSAPublicKeySpec(new BigInteger(1, control), BigInteger.valueOf(65537)));
		return header(id, recipient, sender) + "KEY:" + nextId + ":" +
				Base64.getEncoder().encodeToString(wrap(Cipher.ENCRYPT_MODE, key, secret));
	}

	byte[] unwrap(KeyPair pair) throws Exception {
		if (dataId == null) throw new IllegalArgumentException();
		byte[] secret = wrap(Cipher.DECRYPT_MODE, pair.getPrivate(), control);
		if (secret.length != 32) throw new IllegalArgumentException();
		return secret;
	}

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
		boolean ask = fields[5].startsWith("ASK:");
		boolean reply = fields[5].startsWith("KEY:");
		if (reply && (fields[5].length() != 381 || !fields[5].substring(4, 37).matches("[0-9a-f]{32}:")))
			throw new IllegalArgumentException();
		dataId = reply ? fields[5].substring(4, 36) : null;
		control = ask || reply ? Base64.getDecoder().decode(fields[5].substring(ask ? 4 : 37)) : null;
		if (control != null) {
			if (control.length != 256) throw new IllegalArgumentException();
			sealed = null;
			return;
		}
		sealed = Base64.getDecoder().decode(fields[5]);
		if (sealed.length <= 28 || sealed.length > LIMIT + 28) throw new IllegalArgumentException();
	}

	static String encode(SecretKey key, String from, String to, String text) throws Exception {
		return encode(key, from, to, text, newId());
	}

	static String encode(SecretKey key, String from, String to, String text, String id) throws Exception {
		ByteBuffer raw = StandardCharsets.UTF_8.newEncoder().encode(java.nio.CharBuffer.wrap(text));
		if (raw.remaining() == 0 || raw.remaining() > LIMIT || text.indexOf(0) >= 0)
			throw new IllegalArgumentException();
		byte[] bytes = new byte[raw.remaining()];
		raw.get(bytes);
		String prefix = header(id, from, to);
		Cipher aes = Cipher.getInstance("AES/GCM/NoPadding");
		aes.init(Cipher.ENCRYPT_MODE, key);
		aes.updateAAD(prefix.getBytes(StandardCharsets.US_ASCII));
		byte[] body = aes.doFinal(bytes);
		if (aes.getIV().length != 12) throw new IllegalStateException();
		return prefix + Base64.getEncoder().encodeToString(
				ByteBuffer.allocate(12 + body.length).put(aes.getIV()).put(body).array());
	}

	static final class History {
		private final java.util.Map<String, Long> last = new java.util.HashMap<>();

		boolean accepts(String node, ClipWire clip, long now) {
			return clip.fresh(last.getOrDefault(node, 0L), now);
		}

		void delivered(String node, long time) { last.put(node, time); }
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
