// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.DataOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/**
 * Runs commands as root.
 *
 * We deliberately do NOT hunt for su binaries across the filesystem. Magisk,
 * KernelSU and APatch all expose su at /system/bin/su, so we ask for that one
 * path: invoking it is what makes the root manager show its permission prompt.
 * If root has not been granted yet, the user gets a normal "allow?" dialog —
 * that is the intended flow, not an error to work around.
 */
final class Root {

	private Root() {}

	private static final java.util.concurrent.ThreadPoolExecutor reapers = new java.util.concurrent.ThreadPoolExecutor(
			8, 8, 5, TimeUnit.SECONDS, new java.util.concurrent.ArrayBlockingQueue<>(32), task -> {
				Thread t = new Thread(task, "tailnova-process-reaper"); t.setDaemon(true); return t;
			});
	static { reapers.allowCoreThreadTimeOut(true); }
	private static final java.util.Set<Process> reaping = java.util.concurrent.ConcurrentHashMap.newKeySet();
	static void destroyLater(Process process) {
		if (process == null || !reaping.add(process)) return;
		try {
			reapers.execute(() -> {
				try { process.destroy(); }
				finally { reaping.remove(process); }
			});
		} catch (java.util.concurrent.RejectedExecutionException saturated) {
			reaping.remove(process);
		}
	}

	// Bounded even when the producer never emits a newline.
	static String readFrame(BufferedReader reader) throws IOException {
		StringBuilder frame = new StringBuilder();
		for (int c; (c = reader.read()) != -1; ) {
			if (c == '\n') return frame.toString();
			if (frame.length() >= 8 * 1024 * 1024) throw new IOException("Guard frame too large");
			frame.append((char)c);
		}
		return frame.length() == 0 ? null : frame.toString();
	}

	private static final ScheduledThreadPoolExecutor deadlines = new ScheduledThreadPoolExecutor(1, work -> {
		Thread thread = new Thread(work, "tailnova-deadlines");
		thread.setDaemon(true);
		return thread;
	});
	static {
		deadlines.setRemoveOnCancelPolicy(true);
		deadlines.setKeepAliveTime(5, TimeUnit.SECONDS);
		deadlines.allowCoreThreadTimeOut(true);
	}

	static ScheduledFuture<?> after(long ms, Runnable task) {
		return deadlines.schedule(task, ms, TimeUnit.MILLISECONDS);
	}

	/** Thrown when the root manager refused us, so the UI can offer a retry. */
	static final class Denied extends SecurityException {
		Denied(String m) {
			super(m);
		}
	}

	/**
	 * The command did not finish inside its budget.
	 *
	 * <p>Distinct from a dead channel on purpose: a timed-out command may have
	 * already taken effect (a Taildrop send, a service start), so repeating it
	 * can duplicate the work. This is never retried.
	 */
	static final class Timeout extends Exception {
		Timeout(String m) {
			super(m);
		}
	}

	// Keep a root channel per command lane. The local bypass lane cannot wait on
	// a status query or an update download occupying the general-purpose channel.
	private static final Session GENERAL = new Session(Root::start);
	private static final Session BYPASS = new Session(Root::start);
	private static Process start() throws Exception {
		// /system/bin/su is provided by every supported root solution and is
		// what triggers their permission prompt.
		try {
			return channel(Channel.session);
		} catch (IOException denied) {
			throw new Denied("root permission denied");
		}
	}

	@FunctionalInterface
	interface ChannelFactory {
		Process open() throws Exception;
	}

	enum Channel { session, file, watch, enqueue, status, cancel }

	static Process channel(Channel op) throws IOException {
		if (reapers.getQueue().remainingCapacity() == 0) throw new IOException("guard cleanup busy");
		String command = "exec /data/adb/tailscale/bin/tn-guard " + op.name();
		return new ProcessBuilder("/system/bin/su", "-c", command)
				.redirectError(new java.io.File("/dev/null")).start();
	}

	// Independently cancel an active transfer, even while its data pipe is busy.
	static String cancelTransfer(Process channel, String kind, String id) throws IOException {
		ScheduledFuture<?> timeout = after(12_000, () -> destroyLater(channel));
		try (BufferedReader reply = new BufferedReader(new InputStreamReader(
				channel.getInputStream(), StandardCharsets.US_ASCII))) {
			try (java.io.OutputStream out = channel.getOutputStream()) {
				out.write((kind + " " + id + "\n").getBytes(StandardCharsets.US_ASCII));
			}
			String result = reply.readLine();
			return result == null ? "unknown" : result;
		} finally {
			timeout.cancel(false);
			channel.destroy();
		}
	}

	static String request(long timeoutMs, String... args) throws Exception {
		for (String arg : args) {
			if (arg.indexOf('\0') >= 0) throw new IllegalArgumentException("NUL in argument");
		}
		String payload = String.join("\0", args) + '\0';
		return ("bypass".equals(args[0]) ? BYPASS : GENERAL).once(payload, timeoutMs);
	}

	static final class Session implements AutoCloseable {
		private static final int RUNNING = 0, FINISHED = 1, EXPIRED = 2;

		private final ChannelFactory factory;
		private final java.util.concurrent.locks.ReentrantLock lane = new java.util.concurrent.locks.ReentrantLock();
		private Process proc;
		private ScheduledFuture<?> idle;
		private final java.util.concurrent.atomic.AtomicReference<Process> parked = new java.util.concurrent.atomic.AtomicReference<>();
		private DataOutputStream in;
		private BufferedReader out;

		Session(ChannelFactory factory) {
			this.factory = factory;
		}

		private void open() throws Exception {
			proc = factory.open();
			in = new DataOutputStream(proc.getOutputStream());
			out = new BufferedReader(new InputStreamReader(proc.getInputStream(), StandardCharsets.UTF_8));
		}

		private void cancelIdle() {
			if (idle != null) {
				if (parked.getAndSet(null) == null) proc = null;
				idle.cancel(false);
			}
			idle = null;
		}

		@Override public void close() {
			lane.lock();
			try { closeLane(); } finally { lane.unlock(); }
		}
		private void closeLane() {
			cancelIdle();
			destroyLater(proc);
			proc = null;
			in = null;
			out = null;
		}

		// A lost reply does not establish that the file was never sent.
		String once(String cmd, long timeoutMs) throws Exception {
			long until = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
			if (!lane.tryLock(timeoutMs, TimeUnit.MILLISECONDS)) throw new Timeout("guard command queue timed out");
			try {
				long left = TimeUnit.NANOSECONDS.toMillis(until - System.nanoTime());
				if (left <= 0) throw new Timeout("guard command queue timed out");
				return run(cmd, left);
			} catch (Exception e) { closeLane(); throw e; }
			finally { lane.unlock(); }
		}

		private String run(String cmd, long timeoutMs) throws Exception {
			cancelIdle();
			if (proc == null || !proc.isAlive()) open();
			String text;
			Process running = proc;
			AtomicInteger deadline = new AtomicInteger(RUNNING);
			ScheduledFuture<?> watchdog = after(timeoutMs, () -> {
				if (deadline.compareAndSet(RUNNING, EXPIRED)) destroyLater(running);
			});
			try {
				byte[] frame = cmd.getBytes(StandardCharsets.UTF_8);
				if (frame.length > 17 * 1024) throw new IOException("Request too large");
				in.writeInt(frame.length);
				in.write(frame);
				in.flush();
				text = readFrame(out);
				if (text == null) {
					if (!proc.isAlive() && proc.exitValue() == 1) throw new Denied("root permission denied");
					throw new IOException("Guard disconnected");
				}
			} finally {
				boolean finished = deadline.compareAndSet(RUNNING, FINISHED);
				watchdog.cancel(false);
				if (!finished) {
					throw new Timeout("the command did not finish in " + (timeoutMs / 1000) + "s");
				}
			}

			// Do not acquire a lane lock from the deadline thread. The next
			// request sees the closed process before writing a new command.
			parked.set(running);
			idle = after(5_000, () -> {
				if (parked.compareAndSet(running, null)) destroyLater(running);
			});
			return text;
		}
	}
}
