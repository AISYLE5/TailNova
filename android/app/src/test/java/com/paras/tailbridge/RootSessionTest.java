// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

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

/** Exercises the root shell scheduler without starting su or using a network. */
public final class RootSessionTest {
	private static void check(boolean condition, String message) {
		if (!condition) throw new AssertionError(message);
	}

	public static void main(String[] args) throws Exception {
		blockedStatusDoesNotDelayBypass();
		timeoutDoesNotCloseOtherSession();
		int[] starts = {0};
		FakeShell disconnected = new FakeShell("", true);
		disconnected.destroy();
		try (Root.Session transfer = new Root.Session(() -> { starts[0]++; return disconnected; })) {
			transfer.once("send", 1000);
			throw new AssertionError("Lost reply must fail");
		} catch (IOException expected) {
			check(starts[0] == 1, "A lost transfer reply must not cause a second send");
		}
		System.out.println("Root session isolation tests passed");
	}

	private static void blockedStatusDoesNotDelayBypass() throws Exception {
		FakeShell statusShell = new FakeShell("status", false);
		FakeShell bypassShell = new FakeShell("rules", true);
		Root.Session general = new Root.Session(() -> statusShell);
		Root.Session bypass = new Root.Session(() -> bypassShell);
		ExecutorService workers = Executors.newFixedThreadPool(2);
		try {
			Future<String> status = workers.submit(() -> general.sh("update-check", 10_000));
			check(statusShell.started.await(3, TimeUnit.SECONDS), "Slow command did not start");
			Future<String> rules = workers.submit(() -> bypass.sh("bypass", 5_000));
			check("rules".equals(rules.get(3, TimeUnit.SECONDS)), "Local rules were not returned");
			check(!status.isDone(), "Local rules must finish before the network command");
			statusShell.unblock();
			check("status".equals(status.get(3, TimeUnit.SECONDS)), "Slow response lost");
		} finally {
			statusShell.unblock();
			workers.shutdownNow();
		}
	}

	private static void timeoutDoesNotCloseOtherSession() throws Exception {
		FakeShell statusShell = new FakeShell("unreachable", false);
		FakeShell bypassShell = new FakeShell("rules", false);
		Root.Session general = new Root.Session(() -> statusShell);
		Root.Session bypass = new Root.Session(() -> bypassShell);
		ExecutorService workers = Executors.newFixedThreadPool(2);
		try {
			Future<String> rules = workers.submit(() -> bypass.sh("bypass", 5_000));
			check(bypassShell.started.await(3, TimeUnit.SECONDS), "Local command did not start");
			Future<Boolean> timedOut = workers.submit(() -> {
				try {
					general.sh("update-check", 100);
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

	private static final class FakeShell extends Process {
		final CountDownLatch started = new CountDownLatch(1);
		private final CountDownLatch allowReply = new CountDownLatch(1);
		private final ByteArrayInputStream response;
		volatile boolean destroyed;

		FakeShell(String response, boolean ready) {
			this.response = new ByteArrayInputStream(
					(response + "\n__tailbridge_root_done__ 0\n").getBytes(StandardCharsets.UTF_8));
			if (ready) unblock();
		}

		void unblock() { allowReply.countDown(); }

		@Override public OutputStream getOutputStream() {
			return new ByteArrayOutputStream() {
				@Override public void flush() { started.countDown(); }
			};
		}

		@Override public InputStream getInputStream() {
			return new InputStream() {
				private void awaitReply() throws IOException {
					try {
						allowReply.await();
					} catch (InterruptedException e) {
						Thread.currentThread().interrupt();
						throw new IOException(e);
					}
				}

				@Override public int read() throws IOException {
					awaitReply();
					return destroyed ? -1 : response.read();
				}

				@Override public int read(byte[] b, int off, int len) throws IOException {
					awaitReply();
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
