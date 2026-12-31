// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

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
import android.os.Binder;
import android.os.IInterface;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.PersistableBundle;
import java.lang.reflect.Method;
import java.lang.reflect.Field;
import java.lang.reflect.Proxy;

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

	private static final String TOKEN = "com.aisyle.tailnova.writeId";
	private static final ScheduledThreadPoolExecutor timer = new ScheduledThreadPoolExecutor(1);
	static {
		timer.setRemoveOnCancelPolicy(true);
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
		public Runnable schedule(Runnable task, long delay) {
			var future = timer.schedule(task, delay, TimeUnit.MILLISECONDS);
			return () -> future.cancel(false);
		}
		public AutoCloseable onLockChange(Runnable wake) throws Exception {
			return observeKeyguard(wake);
		}
	});

	// app_process has no application Context. On systems that expose the
	// window manager's Binder listener, register a temporary callback for
	// keyguard changes. Resolve both the signature and transaction constant
	// from the installed framework rather than guessing vendor/AIDL versions.
	// A missing/denied listener is normal and leaves the bounded fallback.
	private static AutoCloseable observeKeyguard(Runnable wake) throws Exception {
		Class<?> wm = Class.forName("android.view.IWindowManager");
		Class<?> type = Class.forName("android.view.IKeyguardLockedStateListener");
		Object manager = service(Context.WINDOW_SERVICE, wm);
		Method add = wm.getMethod("addKeyguardLockedStateListener", type);
		Method remove = wm.getMethod("removeKeyguardLockedStateListener", type);
		Class<?> stub = Class.forName(type.getName() + "$Stub");
		Field transaction = stub.getDeclaredField("TRANSACTION_onKeyguardLockedStateChanged");
		transaction.setAccessible(true);
		int code = transaction.getInt(null);
		String descriptor = type.getName();
		Binder callback = new Binder() {
			@Override protected boolean onTransact(int what, Parcel data, Parcel reply, int flags)
					throws RemoteException {
				if (what != code) return super.onTransact(what, data, reply, flags);
				data.enforceInterface(descriptor);
				// Ignore the supplied lock state: a callback is only a wakeup.
				// Never perform authorization or clipboard IPC on a Binder thread.
				timer.execute(wake);
				if (reply != null) reply.writeNoException();
				return true;
			}
		};
		Object listener = Proxy.newProxyInstance(type.getClassLoader(), new Class<?>[]{type},
				(proxy, method, args) -> {
					switch (method.getName()) {
						case "asBinder": return callback;
						case "hashCode": return System.identityHashCode(proxy);
						case "equals": return proxy == args[0];
						case "toString": return "TailNova keyguard listener";
						default: return null;
					}
				});
		callback.attachInterface((IInterface) listener, descriptor);
		try { add.invoke(manager, listener); }
		catch (Exception failed) {
			try { remove.invoke(manager, listener); } catch (Exception ignored) {}
			throw failed;
		}
		return () -> remove.invoke(manager, listener);
	}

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
		ClipData clip = ClipData.newPlainText("TailNova", text);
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
