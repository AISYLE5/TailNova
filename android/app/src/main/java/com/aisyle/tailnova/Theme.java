// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.view.View;
import android.view.Window;
import android.view.WindowInsetsController;

/** Only operational status, warnings and errors carry hue. */
final class Theme {

	static final int MODE_SYSTEM = 0;
	static final int MODE_LIGHT = 1;
	static final int MODE_DARK = 2;

	private static final String PREFS = "appearance";
	private static final String K_MODE = "theme_mode";
	private static final String K_AMOLED = "amoled_black";

	// ---------------------------------------------------------------- roles
	// Light or dark, resolved by apply() before any view is created.
	static boolean isDark;
	static boolean isAmoled;

	static int primary, onPrimary, primaryContainer, secondaryContainer, onSecondaryContainer;
	static int surface, surfaceContainerLow, surfaceContainer, surfaceContainerHigh, surfaceContainerHighest;
	static int onSurface, onSurfaceVariant, outline, error, errorContainer, success;
	static int text, text2, hint, accent, accentDim, field, hairline, divider, trackOff, ok, warn, err;

	private Theme() {}

	// ------------------------------------------------------------- settings

	private static SharedPreferences prefs(Context c) {
		return c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
	}

	static int mode(Context c) {
		return prefs(c).getInt(K_MODE, MODE_SYSTEM);
	}

	static void setMode(Context c, int mode) {
		prefs(c).edit().putInt(K_MODE, mode).apply();
	}

	static boolean amoled(Context c) {
		return prefs(c).getBoolean(K_AMOLED, true);
	}

	static void applyAmoled(Activity a, boolean on) {
		prefs(a).edit().putBoolean(K_AMOLED, on).apply();
		isAmoled = isDark && on;
		buildPalette(isDark, isAmoled);
		paintWindow(a);
	}

	static boolean systemIsDark(Context c) {
		int night = c.getResources().getConfiguration().uiMode
				& Configuration.UI_MODE_NIGHT_MASK;
		return night == Configuration.UI_MODE_NIGHT_YES;
	}

	static boolean darkNow(Context c) {
		int m = mode(c);
		if (m == MODE_DARK) {
			return true;
		}
		if (m == MODE_LIGHT) {
			return false;
		}
		return systemIsDark(c);
	}

	// ------------------------------------------------------------- applying

	/**
	 * Resolve the palette and put the window into the right state.
	 *
	 * <p>Must run after {@code super.onCreate()} and before
	 * {@code setContentView()}: the theme resource has to be set before the
	 * layout is inflated, or the first frame is drawn with the old one.
	 */
	static void apply(Activity a) {
		boolean dark = darkNow(a);
		a.setTheme(dark ? R.style.Theme_Share_Dark : R.style.Theme_Share_Light);
		isDark = dark;
		isAmoled = dark && amoled(a);
		buildPalette(dark, isAmoled);
		paintWindow(a);
	}

	private static void paintWindow(Activity a) {
		Window w = a.getWindow();
		w.setBackgroundDrawable(new ColorDrawable(surface));
		w.setStatusBarColor(Color.TRANSPARENT);
		w.setNavigationBarColor(surface);
		View decor = w.getDecorView();
		boolean light = !isDark;
		if (Build.VERSION.SDK_INT >= 30) {
			WindowInsetsController controller = w.getInsetsController();
			if (controller != null) {
				setBarAppearance(controller, light);
			} else {
				// A window created before setContentView may not yet be attached.
				decor.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
					@Override
					public void onViewAttachedToWindow(View v) {
						v.removeOnAttachStateChangeListener(this);
						WindowInsetsController attached = w.getInsetsController();
						if (attached != null) setBarAppearance(attached, light);
					}
					@Override public void onViewDetachedFromWindow(View v) {}
				});
			}
		} else {
			setLegacyBarAppearance(decor, light);
		}
	}

	private static void setBarAppearance(WindowInsetsController controller, boolean light) {
		int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
				| WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
		controller.setSystemBarsAppearance(light ? mask : 0, mask);
	}

	@SuppressWarnings("deprecation") // API 26–29 do not expose WindowInsetsController.
	private static void setLegacyBarAppearance(View decor, boolean light) {
		int mask = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
		int flags = decor.getSystemUiVisibility();
		decor.setSystemUiVisibility(light ? flags | mask : flags & ~mask);
	}

	// -------------------------------------------------------------- palette

	static void buildPalette(boolean dark, boolean black) {
		surface = dark ? (black ? Color.BLACK : 0xFF101010) : 0xFFF4F4F4;
		surfaceContainer = dark ? 0xFF1C1C1C : Color.WHITE;
		surfaceContainerLow = surfaceContainer;
		surfaceContainerHigh = dark ? 0xFF2C2C2C : 0xFFF4F4F4;
		surfaceContainerHighest = dark ? 0xFF393939 : 0xFFE5E5E5;
		text = onSurface = dark ? Color.WHITE : 0xFF151515;
		text2 = onSurfaceVariant = dark ? 0xFFBDBDBD : 0xFF5C5C5C;
		hint = outline = dark ? 0xFFB0B0B0 : 0xFF656565;
		divider = hairline = dark ? 0xFF424242 : 0xFFD3D3D3;
		trackOff = dark ? 0xFF707070 : 0xFF919191;
		field = surfaceContainerHigh;

		primary = accent = dark ? Color.WHITE : Color.BLACK;
		onPrimary = dark ? Color.BLACK : Color.WHITE;
		accentDim = withAlpha(primary, dark ? 0x30 : 0x18);
		primaryContainer = secondaryContainer = mix(surfaceContainer, primary, dark ? 0.18f : 0.08f);
		onSecondaryContainer = primary;
		err = error = dark ? 0xFFFF7971 : 0xFFCC2822;
		errorContainer = dark ? 0xFF441F20 : 0xFFFFECEB;
		ok = success = dark ? 0xFF53D980 : 0xFF127A3E;
		warn = dark ? 0xFFFFBC56 : 0xFF995000;
	}

	static int withAlpha(int color, int alpha) {
		return (color & 0x00FFFFFF) | ((alpha & 0xFF) << 24);
	}

	static int mix(int a, int b, float t) {
		float p = 1f - t;
		int r = (int) (Color.red(a) * p + Color.red(b) * t);
		int g = (int) (Color.green(a) * p + Color.green(b) * t);
		int bl = (int) (Color.blue(a) * p + Color.blue(b) * t);
		return Color.rgb(r, g, bl);
	}
}
