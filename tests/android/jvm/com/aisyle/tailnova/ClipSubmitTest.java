// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

public final class ClipSubmitTest {
	private static final class Channel extends Process {
		final ByteArrayOutputStream written = new ByteArrayOutputStream();
		final ByteArrayInputStream reply;
		boolean destroyed;

		Channel(String response) { reply = new ByteArrayInputStream(response.getBytes(StandardCharsets.US_ASCII)); }
		@Override public OutputStream getOutputStream() { return written; }
		@Override public InputStream getInputStream() { return reply; }
		@Override public InputStream getErrorStream() { return InputStream.nullInputStream(); }
		@Override public int waitFor() { return 0; }
		@Override public int exitValue() { return 0; }
		@Override public void destroy() { destroyed = true; }
	}

	private static void recover(String firstReply, String statusReply, int expected, int queuedExpected) throws Exception {
		Channel first = new Channel(firstReply), status = new Channel(statusReply);
		List<Root.Channel> calls = new ArrayList<>();
		int[] queued = {0};
		int result = ClipSubmit.send("peer", "中文", () -> queued[0]++, new SendCancellation(), op -> {
			calls.add(op);
			if (op == Root.Channel.status) check(first.destroyed, "close original channel before lookup");
			return op == Root.Channel.enqueue ? first : status;
		});
		check(result == expected && queued[0] == queuedExpected, "delivery/queue acknowledgement");
		check(calls.equals(List.of(Root.Channel.enqueue, Root.Channel.status)), "query by ID exactly once");
		DataInputStream frame = new DataInputStream(new ByteArrayInputStream(first.written.toByteArray()));
		String id = frame.readUTF();
		check("peer".equals(frame.readUTF()), "destination");
		check("中文".equals(new String(frame.readNBytes(frame.readInt()), StandardCharsets.UTF_8)), "body");
		check(frame.available() == 0 && id.equals(status.written.toString(StandardCharsets.US_ASCII)), "no body replay");
		check(status.destroyed, "close status channel");
	}

	public static void main(String[] args) throws Exception {
		recover("", "done 2\n", ClipSubmit.ACCEPTED, 0); // queue acknowledgement lost
		recover("queued\n", "done 1\n", ClipSubmit.WRITTEN, 1); // final receipt lost
		recover("", "unknown\n", ClipSubmit.UNCONFIRMED, 0);
		Channel busy = new Channel("busy\n");
		try {
			ClipSubmit.send("peer", "text", () -> { throw new AssertionError("queued"); }, new SendCancellation(), op -> {
				check(op == Root.Channel.enqueue, "busy is definitive");
				return busy;
			});
			throw new AssertionError("busy must remain distinct");
		} catch (ClipSubmit.Busy expected) { check(busy.destroyed, "busy channel closed"); }
		Channel invalid = new Channel("invalid\n");
		check(ClipSubmit.send("peer", "text", () -> { throw new AssertionError("queued"); }, new SendCancellation(), op -> {
			check(op == Root.Channel.enqueue, "invalid input is definitive");
			return invalid;
		}) == ClipSubmit.REJECTED, "invalid response");
		SendCancellation before = new SendCancellation();
		before.request();
		check(ClipSubmit.send("peer", "text", () -> {}, before, op -> {
			throw new AssertionError("cancelled before opening");
		}) == ClipSubmit.CANCELLED, "pre-cancel");
		for (int expected : new int[]{ClipSubmit.CANCELLED, ClipSubmit.UNCONFIRMED}) {
			Channel result = new Channel("queued\ndone " + expected + "\n");
			check(ClipSubmit.send("peer", "text", () -> {}, new SendCancellation(), op -> result)
					== expected, "distinct cancellation receipt");
		}
		// A cancel after the queue ack must use the same ID, never a new body.
		SendCancellation active = new SendCancellation();
		Channel accepted = new Channel("queued\n"), stopped = new Channel("done 3\n");
		int[] cancelCalls = {0};
		check(ClipSubmit.send("peer", "text", active::request, active, op -> {
			if (op == Root.Channel.enqueue) return accepted;
			check(op == Root.Channel.cancel, "cancel must not replay or query a new job");
			cancelCalls[0]++;
			return stopped;
		}) == ClipSubmit.CANCELLED, "queued cancellation receipt");
		DataInputStream frame = new DataInputStream(new ByteArrayInputStream(accepted.written.toByteArray()));
		check(cancelCalls[0] == 1 && stopped.written.toString(StandardCharsets.US_ASCII)
				.equals("clip " + frame.readUTF() + "\n"), "same cancellation ID");
		Channel noAck = new Channel("");
		check(ClipSubmit.send("peer", "text", () -> {}, new SendCancellation(), op -> {
			if (op == Root.Channel.enqueue) return noAck;
			check(op == Root.Channel.status, "never retry body when lookup fails");
			throw new IOException("unavailable status");
		}) == ClipSubmit.UNCONFIRMED, "failed acknowledgement recovery is uncertain");
		System.out.println("PASS ClipSubmit");
	}
}
