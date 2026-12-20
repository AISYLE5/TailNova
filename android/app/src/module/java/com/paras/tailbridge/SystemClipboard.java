// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.ActivityManager;
import android.content.ClipData;
import android.content.ClipDescription;
import android.os.SystemClock;
import java.util.UUID;
import java.util.concurrent.Callable;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import android.content.Context;
import android.os.IBinder;
import android.os.PersistableBundle;
import java.lang.reflect.Method;

/** ClipboardService bridge for the root module; only reads description metadata for our own refresh. */
final class SystemClipboard {
	private static final String CALLER = "com.android.shell";
	private SystemClipboard() {}

	private static Object service(String name, Class<?> type) throws Exception {
		Class<?> registry = Class.forName("android.os.ServiceManager");
		IBinder binder = (IBinder) registry.getMethod("getService", String.class).invoke(null, name);
		if (binder == null) throw new IllegalStateException();
		Class<?> stub = Class.forName(type.getName() + "$Stub");
		return stub.getMethod("asInterface", IBinder.class).invoke(null, binder);
	}

	static boolean ownerReady() throws Exception {
		int user = (Integer) ActivityManager.class.getMethod("getCurrentUser").invoke(null);
		if (user != 0) return false;
		Class<?> type = Class.forName("android.os.IUserManager");
		return (Boolean) type.getMethod("isUserUnlocked", int.class).invoke(service("user", type), user);
	}

	private static final String TOKEN = "com.paras.tailbridge.writeId";
	private static final ScheduledThreadPoolExecutor timer = new ScheduledThreadPoolExecutor(1);
	static {
		timer.setKeepAliveTime(1, TimeUnit.SECONDS);
		timer.allowCoreThreadTimeOut(true);
	}

	private static final ClipRefresh refresh = new ClipRefresh(new ClipRefresh.Platform() {
		public long now() { return SystemClock.elapsedRealtime(); }
		public boolean owner() throws Exception { return ownerReady(); }
		public boolean locked() throws Exception {
			Class<?> trust = Class.forName("android.app.trust.ITrustManager");
			Object manager = service("trust", trust);
			try {
				return (Boolean) trust.getMethod("isDeviceLocked", int.class, int.class).invoke(manager, 0, 0);
			} catch (NoSuchMethodException old) {
				return (Boolean) trust.getMethod("isDeviceLocked", int.class).invoke(manager, 0);
			}
		}
		public boolean put(String text, String token, String expected, long deadline) throws Exception {
			return writeClip(text, token, expected, deadline);
		}
		public void schedule(Runnable task, long delay) {
			timer.schedule(task, delay, TimeUnit.MILLISECONDS);
		}
	});

	static boolean write(String text, Callable<Boolean> authorized) throws Exception {
		return refresh.write(text, UUID.randomUUID().toString(), 120000L, authorized);
	}

	private static boolean matches(Class<?> type, Object manager, String expected) throws Exception {
		Class<?>[][] signatures = {{String.class, String.class, int.class, int.class},
				{String.class, String.class, int.class}, {String.class, int.class}, {String.class}};
		Object[][] args = {{CALLER, null, 0, 0}, {CALLER, null, 0}, {CALLER, 0}, {CALLER}};
		for (int i = 0; i < signatures.length; i++) {
			try {
				ClipDescription desc = (ClipDescription) type.getMethod("getPrimaryClipDescription", signatures[i])
						.invoke(manager, args[i]);
				return desc != null && desc.getExtras() != null
						&& expected.equals(desc.getExtras().getString(TOKEN));
			} catch (NoSuchMethodException absent) { /* try previous API */ }
		}
		return false;
	}

	private static boolean writeClip(String text, String token, String expected, long deadline) throws Exception {
		Class<?> type = Class.forName("android.content.IClipboard");
		Object manager = service(Context.CLIPBOARD_SERVICE, type);
		ClipData clip = ClipData.newPlainText("TailBridge", text);
		PersistableBundle flags = new PersistableBundle();
		flags.putBoolean("android.content.extra.IS_SENSITIVE", true);
		if (token != null) flags.putString(TOKEN, token);
		clip.getDescription().setExtras(flags);
		// Select by signature rather than API level; vendor backports differ.
		Class<?>[] head = {ClipData.class, String.class};
		Class<?>[][] tails = {
			{String.class, int.class, int.class}, {String.class, int.class}, {int.class}, {}
		};
		Object[][] values = {{null, 0, 0}, {null, 0}, {0}, {}};
		for (int i = 0; i < tails.length; i++) {
			Class<?>[] signature = new Class<?>[head.length + tails[i].length];
			System.arraycopy(head, 0, signature, 0, head.length);
			System.arraycopy(tails[i], 0, signature, head.length, tails[i].length);
			Method method;
			try {
				method = type.getMethod("setPrimaryClip", signature);
			} catch (NoSuchMethodException absent) {
				continue;
			}
			Object[] args = new Object[signature.length];
			args[0] = clip;
			args[1] = CALLER;
			System.arraycopy(values[i], 0, args, head.length, values[i].length);
			if (!ownerReady()) throw new SecurityException();
			// Perform this check last. Android has no atomic compare-and-set for clips.
			if (expected != null && !matches(type, manager, expected)) return false;
			if (SystemClock.elapsedRealtime() >= deadline) return false;
			method.invoke(manager, args);
			return true;
		}
		throw new NoSuchMethodException("IClipboard.setPrimaryClip");
	}
}
