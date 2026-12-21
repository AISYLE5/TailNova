// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.Activity;
import android.app.LocaleManager;
import android.content.Context;
import android.content.res.Configuration;
import android.os.Build;
import android.os.LocaleList;

final class AppLanguage {
	private static final String[] TAGS = { "", "zh-Hans", "en-US" };
	private static final String PREFS = "app_language";
	private static final String TAG = "tag";

	private AppLanguage() {}

	private static String storedTag(Context context) {
		return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(TAG, "");
	}

	static Context localized(Context context) {
		// Android 13+ applies the system-managed choice across the app.
		if (Build.VERSION.SDK_INT >= 33) return context;
		String tag = storedTag(context);
		if (tag.isEmpty()) return context;
		Configuration override = new Configuration();
		override.setLocales(LocaleList.forLanguageTags(tag));
		return context.createConfigurationContext(override);
	}

	static int selected(Context context) {
		LocaleList locales = Build.VERSION.SDK_INT >= 33
				? context.getSystemService(LocaleManager.class).getApplicationLocales()
				: LocaleList.forLanguageTags(storedTag(context));
		if (locales.isEmpty()) return 0;
		switch (locales.get(0).getLanguage()) {
			case "zh": return 1;
			case "en": return 2;
			default: return 0;
		}
	}

	static void select(Activity activity, int index) {
		if (index < 0 || index >= TAGS.length || index == selected(activity)) return;
		String tag = TAGS[index];
		if (Build.VERSION.SDK_INT >= 33) {
			activity.getSystemService(LocaleManager.class)
					.setApplicationLocales(LocaleList.forLanguageTags(tag));
		} else {
			activity.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
					.edit().putString(TAG, tag).apply();
			activity.recreate();
		}
	}
}
