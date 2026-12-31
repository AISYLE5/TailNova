// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;

/** Exercises the guard session scheduler without starting su or using a network. */
public final class RootSessionTest {
	public static void main(String[] args) throws Exception {
		timeoutDoesNotCloseOtherSession();
		timeoutIncludesQueueWait();
		int[] starts = {0};
		FakeShell disconnected = new FakeShell("", true);
		disconnected.destroy();
		try (Root.Session transfer = new Root.Session(() -> { starts[0]++; return disconnected; })) {
			transfer.once("send", 1000);
			throw new AssertionError("Lost reply must fail");
		} catch (IOException expected) {
			check(starts[0] == 1, "A lost transfer reply must not cause a second send");
		}
		System.out.println("PASS RootSession");
	}

	private static void timeoutDoesNotCloseOtherSession() throws Exception {
		FakeShell statusShell = new FakeShell("unreachable", false);
		FakeShell bypassShell = new FakeShell("rules", false);
		Root.Session general = new Root.Session(() -> statusShell);
		Root.Session bypass = new Root.Session(() -> bypassShell);
		ExecutorService workers = Executors.newFixedThreadPool(2);
		try {
			Future<String> rules = workers.submit(() -> bypass.once("bypass", 5_000));
			check(bypassShell.started.await(3, TimeUnit.SECONDS), "Local command did not start");
			Future<Boolean> timedOut = workers.submit(() -> {
				try {
					general.once("update-check", 100);
					return false;
				} catch (Root.Timeout expected) {
					return true;
				}
			});
			check(timedOut.get(3, TimeUnit.SECONDS), "Network call should time out");
			check(statusShell.destroyed, "Timed-out process must be closed");
			check(!bypassShell.destroyed, "Timeout closed the local rules session");
			bypassShell.unblock();
			check("rules".equals(rules.get(3, TimeUnit.SECONDS)), "Local response lost");
		} finally {
			statusShell.unblock();
			bypassShell.unblock();
			workers.shutdownNow();
		}
	}

	private static void timeoutIncludesQueueWait() throws Exception {
		FakeShell shell = new FakeShell("status", false);
		try (Root.Session lane = new Root.Session(() -> shell)) {
			ExecutorService workers = Executors.newSingleThreadExecutor();
			try {
				Future<String> first = workers.submit(() -> lane.once("status", 3000));
				check(shell.started.await(2, TimeUnit.SECONDS), "first command began");
				long before = System.nanoTime();
				try {
					lane.once("queued", 100);
					throw new AssertionError("queue timeout not applied");
				} catch (Root.Timeout expected) {
					check(TimeUnit.NANOSECONDS.toMillis(System.nanoTime()-before) < 1000, "queue deadline exceeded");
					check(!shell.destroyed, "admission timeout killed unrelated active command");
				}
				shell.unblock();
				check("status".equals(first.get(2,TimeUnit.SECONDS)), "active command unaffected");
			} finally { shell.unblock(); workers.shutdownNow(); }
		}
	}

	private static final class FakeShell extends Process {
		final CountDownLatch started = new CountDownLatch(1);
		private final CountDownLatch allowReply = new CountDownLatch(1);
		private final ByteArrayInputStream response;
		volatile boolean destroyed;

		FakeShell(String response, boolean immediate) {
			this.response = new ByteArrayInputStream(
					(response + "\n").getBytes(StandardCharsets.UTF_8));
			if (immediate) unblock();
		}

		void unblock() { allowReply.countDown(); }

		@Override public OutputStream getOutputStream() {
			return new ByteArrayOutputStream() {
				@Override public void flush() { started.countDown(); }
			};
		}

		@Override public InputStream getInputStream() {
			return new InputStream() {
				@Override public int read() throws IOException {
					byte[] one = new byte[1];
					int n = read(one, 0, 1);
					return n < 0 ? -1 : one[0] & 0xff;
				}

				@Override public int read(byte[] b, int off, int len) throws IOException {
					try {
						allowReply.await();
					} catch (InterruptedException e) {
						Thread.currentThread().interrupt();
						throw new IOException(e);
					}
					return destroyed ? -1 : response.read(b, off, len);
				}
			};
		}

		@Override public InputStream getErrorStream() {
			return new ByteArrayInputStream(new byte[0]);
		}

		@Override public int waitFor() { return 0; }

		@Override public int exitValue() { return 0; }

		@Override public void destroy() {
			destroyed = true;
			unblock();
		}
	}
}
