// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.ActivityManager;
import android.content.ClipData;
import android.content.Context;
import android.os.IBinder;
import android.os.PersistableBundle;
import java.lang.reflect.Method;

/** ClipboardService bridge for the root module; no APK Context or clipboard reads. */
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

	static boolean unlocked() throws Exception {
		// The old receiver was registered in user 0. Never write the owner's
		// clipboard while another Android user is active.
		int user = (Integer) ActivityManager.class.getMethod("getCurrentUser").invoke(null);
		if (user != 0) return false;
		Class<?> trust = Class.forName("android.app.trust.ITrustManager");
		Object manager = service("trust", trust);
		Method locked;
		try {
			locked = trust.getMethod("isDeviceLocked", int.class, int.class);
		} catch (NoSuchMethodException old) {
			return !((Boolean) trust.getMethod("isDeviceLocked", int.class).invoke(manager, user));
		}
		return !((Boolean) locked.invoke(manager, user, 0));
	}

	static void write(String text) throws Exception {
		Class<?> type = Class.forName("android.content.IClipboard");
		Object manager = service(Context.CLIPBOARD_SERVICE, type);
		ClipData clip = ClipData.newPlainText("TailBridge", text);
		PersistableBundle flags = new PersistableBundle();
		flags.putBoolean("android.content.extra.IS_SENSITIVE", true);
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
			method.invoke(manager, args);
			return;
		}
		throw new NoSuchMethodException("IClipboard.setPrimaryClip");
	}
}
