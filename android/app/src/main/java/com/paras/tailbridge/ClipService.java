// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.SystemClock;
import android.system.Os;
import android.system.OsConstants;
import android.os.FileObserver;
import java.util.concurrent.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.Set;

/** Module-only app_process entry point. Only root peers may enqueue or dispatch. */
public final class ClipService {
	private static final String SOCKET = "tailscaled-reborn.clip2.v1";
	private static final int SOCKET_TIMEOUT = 10_000;
	private static final int WIRE_LIMIT = 350_000;
	static final int MAX_TARGETS = 8;
	private static final ClipJobs JOBS = new ClipJobs();

	private ClipService() {}

	// The 150 s grace covers a full locked refresh and a pending exchange.
	// Synchronize admission with retirement. Never replay a dispatched request.
	private static final long GRACE = 150_000;
	private static long lastUse = SystemClock.elapsedRealtime();
	private static int active;
	private static synchronized void enter() { active++; }
	private static synchronized void leave() {
		active--;
		lastUse = SystemClock.elapsedRealtime();
	}

	private static synchronized void retire() {
		if (active == 0 && !JOBS.active() && SystemClock.elapsedRealtime() - lastUse >= GRACE)
			System.exit(0);
	}

	public static void main(String[] args) {
		try {
			if (args.length != 1 || Os.getuid() != 0) System.exit(2);
			if ("serve".equals(args[0])) serve();
			else client(args[0]);
		} catch (Exception | LinkageError ignored) {
			// Never print exception details: payloads and clipboard contents are private.
			System.exit(2);
		}
	}

	private static void serve() throws Exception {
		try (LocalServerSocket listener = new LocalServerSocket(SOCKET)) {
			try (FileWriter pid = new FileWriter("/data/adb/tailscale/run/clipboard.pid")) {
				pid.write(Integer.toString(Os.getpid()) + "\n");
			}
			new Deliveries().start();
			ThreadPoolExecutor clients = new ThreadPoolExecutor(2, 2, 0, TimeUnit.SECONDS,
					new ArrayBlockingQueue<>(8));
			for (;;) {
				LocalSocket client = listener.accept();
				try {
					if (client.getPeerCredentials().getUid() != 0) { client.close(); continue; }
					enter();
					try {
						clients.execute(() -> {
							try { serveClient(client); } finally { leave(); }
						});
					} catch (RejectedExecutionException busy) {
						leave();
						throw busy;
					}
				} catch (Exception ignored) { client.close(); }
			}
		} finally {
			JOBS.close();
		}
	}

	private static void serveClient(LocalSocket client) {
		try (LocalSocket socket = client) {
			socket.setSoTimeout(SOCKET_TIMEOUT);
			DataInputStream in = new DataInputStream(socket.getInputStream());
			DataOutputStream out = new DataOutputStream(socket.getOutputStream());
			out.writeUTF(dispatch(in));
			out.flush();
		} catch (Exception ignored) { /* bad or disconnected client */ }
	}

	// The shell owns file removal. Its compatibility pass reuses the cached
	// result of the same bytes, even if it raced the first close/rename event.
	private static final class Deliveries {
		final ScheduledThreadPoolExecutor worker = new ScheduledThreadPoolExecutor(1);
		final java.util.concurrent.atomic.AtomicBoolean queued = new java.util.concurrent.atomic.AtomicBoolean();
		final File[] dirs = {new File(System.getenv().getOrDefault("TS_DROP_DIR","/sdcard/Download/Taildrop")),
				new File("/data/adb/tailscale/inbox")};
		final FileObserver[] watches = new FileObserver[dirs.length];
		final java.util.Set<File> pending = ConcurrentHashMap.newKeySet();
		final long[] inodes = new long[dirs.length];

		void start() {
			worker.scheduleWithFixedDelay(this::refresh, 0, 30, TimeUnit.SECONDS);
		}

		void refresh() {
			retire();
			for (int i = 0; i < dirs.length; i++) {
				try {
					long inode = Os.stat(dirs[i].getPath()).st_ino;
					if (watches[i] != null && inode == inodes[i]) continue;
					if (watches[i] != null) watches[i].stopWatching();
					File dir = dirs[i];
					watches[i] = new FileObserver(dirs[i].getPath(), FileObserver.MOVED_TO | FileObserver.CLOSE_WRITE
							| FileObserver.MOVE_SELF | FileObserver.DELETE_SELF) {
						public void onEvent(int event, String name) {
							if (name == null) schedule();
							else if (protocol(name)) {
								File file = new File(dir, name);
								if (pending.size() >= 128) schedule();
								else if (pending.add(file)) worker.execute(() -> {
									pending.remove(file);
									process(file);
								});
							}
						}
					};
					watches[i].startWatching();
					inodes[i] = inode;
				} catch (Exception ignored) { inodes[i] = 0; }
			}
			schedule();
		}

		static boolean protocol(String name) {
			return name.length() == 47 && name.matches("TBCLIP[23]-[0-9a-f]{32}\\.tbclip");
		}

		void schedule() {
			if (queued.compareAndSet(false, true)) worker.execute(() -> {
				queued.set(false);
				for (File dir : dirs) {
					File[] files = dir.listFiles((d, name) -> protocol(name));
					if (files == null) continue;
					for (File file : files) process(file);
				}
			});
		}

		void process(File file) {
			enter();
			try {
				FileDescriptor fd = Os.open(file.getPath(), OsConstants.O_RDONLY |
						OsConstants.O_NOFOLLOW | OsConstants.O_NONBLOCK, 0);
				try {
					if (!OsConstants.S_ISREG(Os.fstat(fd).st_mode)) return;
					String raw = new String(limited(new FileInputStream(fd), WIRE_LIMIT),
							StandardCharsets.US_ASCII);
					if (raw.startsWith(file.getName().substring(0, 7) + "|"))
						ClipDaemon.receive(raw, SystemClock.elapsedRealtime() + 7000, file.getName());
				} finally { Os.close(fd); }
			} catch (Exception ignored) { /* shell retries transient failures */ }
			finally { leave(); }
		}
	}

	private static String dispatch(DataInputStream in) throws Exception {
		switch (in.readUTF()) {
		case "receive":
			String raw = new String(readFrame(in, WIRE_LIMIT), StandardCharsets.US_ASCII);
			return Integer.toString(ClipDaemon.receive(raw, SystemClock.elapsedRealtime() + 7000));
		case "enqueue":
			String id = readId(in);
			int count = in.readUnsignedByte();
			if (count < 1 || count > MAX_TARGETS) throw new IOException();
			Set<String> targets = new java.util.LinkedHashSet<>();
			for (int i = 0; i < count; i++) {
				String target = in.readUTF();
				if (target.length() > 128 || !target.matches("[A-Za-z0-9_-]+") || !targets.add(target))
					throw new IOException();
			}
			String text = StandardCharsets.UTF_8.newDecoder().decode(
					java.nio.ByteBuffer.wrap(readFrame(in, ClipWire.LIMIT))).toString();
			if (text.isEmpty() || text.indexOf(0) >= 0) throw new IOException();
			return JOBS.enqueue(id, () -> ClipDaemon.send(targets, text));
		case "status":
			return JOBS.status(readId(in));
		default:
			throw new IOException();
		}
	}

	private static String readId(DataInputStream in) throws IOException {
		String id = in.readUTF();
		if (!id.matches("[0-9a-f]{32}")) throw new IOException();
		return id;
	}

	private static byte[] readFrame(DataInputStream in, int max) throws IOException {
		int n = in.readInt();
		if (n <= 0 || n > max) throw new IOException();
		byte[] data = new byte[n];
		in.readFully(data);
		return data;
	}

	private static byte[] limited(InputStream in, int max) throws IOException {
		ByteArrayOutputStream buf = new ByteArrayOutputStream();
		byte[] chunk = new byte[4096];
		for (int n; (n = in.read(chunk)) != -1;) {
			if (buf.size() + n > max) throw new IOException();
			buf.write(chunk, 0, n);
		}
		return buf.toByteArray();
	}

	// The abstract socket elects exactly one server even on simultaneous
	// cold starts. Only retry before any client bytes have been written.
	private static LocalSocket connect() throws IOException {
		long until = SystemClock.elapsedRealtime() + 3500;
		boolean started = false;
		for (;;) {
			LocalSocket socket = new LocalSocket();
			try {
				socket.connect(new LocalSocketAddress(SOCKET));
				return socket;
			} catch (IOException unavailable) {
				socket.close();
				if (SystemClock.elapsedRealtime() >= until) throw unavailable;
				if (!started) {
					File devNull = new File("/dev/null");
					new ProcessBuilder("/system/bin/nohup", "/data/adb/tailscale/scripts/tailscaled.clipboard", "serve")
							.redirectInput(devNull).redirectOutput(devNull).redirectError(devNull).start();
					started = true;
				}
				SystemClock.sleep(40);
			}
		}
	}

	private static void client(String command) throws Exception {
		int limit;
		switch (command) {
		case "receive": limit = WIRE_LIMIT; break;
		case "enqueue": limit = 360_000; break;
		case "status": limit = 32; break;
		default: throw new IOException();
		}
		byte[] input = limited(System.in, limit);
		try (LocalSocket socket = connect()) {
			if (socket.getPeerCredentials().getUid() != 0) throw new IOException();
			socket.setSoTimeout(SOCKET_TIMEOUT);
			DataOutputStream out = new DataOutputStream(socket.getOutputStream());
			out.writeUTF(command);
			if ("receive".equals(command)) out.writeInt(input.length);
			if ("status".equals(command)) out.writeUTF(new String(input, StandardCharsets.US_ASCII));
			else out.write("enqueue".equals(command) ? Base64.getDecoder().decode(input) : input);
			out.flush();
			System.out.println(new DataInputStream(socket.getInputStream()).readUTF());
		}
	}
}
