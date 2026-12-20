// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.paras.tailbridge;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicInteger;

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

	/** Thrown when the root manager refused us, so the UI can offer a retry. */
	static final class Denied extends SecurityException {
		Denied(String m) {
			super(m);
		}
	}

	/**
	 * The command did not finish inside its budget.
	 *
	 * <p>Distinct from a dead shell on purpose: a timed-out command may have
	 * already taken effect (a Taildrop send, a service start), so repeating it
	 * can duplicate the work. This is never retried.
	 */
	static final class Timeout extends Exception {
		Timeout(String m) {
			super(m);
		}
	}

	// Keep a root shell per command lane. The local bypass lane cannot wait on
	// a status query or an update download occupying the general-purpose shell.
	private static final Session GENERAL = new Session(Root::start);
	private static final Session BYPASS = new Session(Root::start);
	private static final Session CLIPBOARD = new Session(Root::start);
	private static Process start() throws Exception {
		// /system/bin/su is provided by every supported root solution and is
		// what triggers their permission prompt.
		try {
			return Runtime.getRuntime().exec(new String[] { "/system/bin/su" });
		} catch (Exception first) {
			try {
				// Very unusual (root not installed at all): fall back to PATH.
				return Runtime.getRuntime().exec(new String[] { "su" });
			} catch (Exception ignored) {
				// The binary is there but could not be run.
				//
				// That is what a root manager that has not granted this app
				// permission looks like: Android reports a denied exec as
				// "no such file or directory" rather than saying the policy
				// stopped it, which is deliberate -- it does not want to tell
				// an app that it is talking to a root manager at all.
				//
				// So this is a permission problem, not a broken module, and
				// it has to be reported as one. Left as a plain exception it
				// became "the module is not installed or is broken", which
				// sent the user looking for a module that was working.
				throw new Denied("root permission denied");
			}
		}
	}

	@FunctionalInterface
	interface ShellFactory {
		Process open() throws Exception;
	}

	static Session transfer() { return new Session(Root::start); }

	static final class Session implements AutoCloseable {
		private static final String MARK = "__tailbridge_root_done__";
		private static final int RUNNING = 0, FINISHED = 1, EXPIRED = 2;

		private final ShellFactory factory;
		private Process proc;
		private OutputStreamWriter in;
		private BufferedReader out;

		Session(ShellFactory factory) {
			this.factory = factory;
		}

		private void open() throws Exception {
			proc = factory.open();
			in = new OutputStreamWriter(proc.getOutputStream(), StandardCharsets.UTF_8);
			out = new BufferedReader(new InputStreamReader(proc.getInputStream(), StandardCharsets.UTF_8));
		}

		@Override public synchronized void close() {
			try {
				if (proc != null) proc.destroy();
			} catch (Throwable ignored) {
			}
			proc = null;
			in = null;
			out = null;
		}

		// A lost reply does not establish that the file was never sent.
		synchronized String once(String cmd, long timeoutMs) throws Exception {
			try {
				return run(cmd, timeoutMs);
			} catch (Exception e) {
				close();
				throw e;
			}
		}

		/** Serialize commands within this lane. */
		synchronized String sh(String cmd, long timeoutMs) throws Exception {
			for (int attempt = 0; attempt < 2; attempt++) {
				try {
					return run(cmd, timeoutMs);
				} catch (Denied | Timeout e) {
					// Never retry a timeout: the command may already have taken effect.
					throw e;
				} catch (Exception e) {
					close();
				}
			}
			throw new Denied("root permission denied");
		}

		private String run(String cmd, long timeoutMs) throws Exception {
			if (proc == null) open();
			StringBuilder sb = new StringBuilder();
			// Keep the shell open; the end marker carries the exit status.
			in.write("{ " + cmd + " < /dev/null ; } 2>&1\n");
			in.write("printf '%s %s\\n' '" + MARK + "' \"$?\"\n");
			in.flush();

			// Only destroy the process captured for this command, never a new
			// process (or the other lane) when the deadline races completion.
			Process running = proc;
			AtomicInteger deadline = new AtomicInteger(RUNNING);
			Thread watchdog = new Thread(() -> {
				try {
					Thread.sleep(timeoutMs);
				} catch (InterruptedException ignored) {
					return;
				}
				if (deadline.compareAndSet(RUNNING, EXPIRED)) running.destroy();
			}, "tailbridge-root-timeout");
			watchdog.setDaemon(true);
			watchdog.start();

			int code = 0;
			try {
				while (true) {
					String line = out.readLine();
					if (line == null) throw new IOException("the root shell ended");
					if (line.startsWith(MARK)) {
						try {
							code = Integer.parseInt(line.substring(MARK.length()).trim());
						} catch (NumberFormatException ignored) {
							code = 0;
						}
						break;
					}
					sb.append(line).append('\n');
				}
			} finally {
				boolean finished = deadline.compareAndSet(RUNNING, FINISHED);
				watchdog.interrupt();
				if (!finished) {
					close();
					throw new Timeout("the command did not finish in " + (timeoutMs / 1000) + "s");
				}
			}

			String text = sb.toString().trim();
			if ((text.isEmpty() && code != 0) || text.contains("Permission denied")
					|| text.contains("not allowed")) {
				throw new Denied(text.isEmpty() ? "root permission denied" : text);
			}
			return text;
		}
	}

	static String sh(String cmd, long timeoutMs) throws Exception {
		return GENERAL.sh(cmd, timeoutMs);
	}

	static String sh(String cmd) throws Exception {
		return sh(cmd, 120_000);
	}

	static String shClipboard(String cmd, long timeoutMs) throws Exception {
		return CLIPBOARD.sh(cmd, timeoutMs);
	}

	static String shBypass(String cmd, long timeoutMs) throws Exception {
		return BYPASS.sh(cmd, timeoutMs);
	}
}
