// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Activity;
import android.content.Intent;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONException;
import org.json.JSONObject;

/** Standalone bypass rule manager and editor, independent of daemon status. */
public final class BypassActivity extends Activity {
	private static final String INDEX = "index";
	private static final String SNAPSHOT = "snapshot";
	private static final String LIST = "list";
	private BypassScreen list, editor;

	static void openList(Activity activity) {
		start(activity, new Intent(activity, BypassActivity.class).putExtra(LIST, true));
	}

	static void open(Activity activity, int index, JSONObject snapshot) {
		start(activity, new Intent(activity, BypassActivity.class).putExtra(INDEX, index)
				.putExtra(SNAPSHOT, snapshot.toString()));
	}

	@SuppressWarnings("deprecation")
	private static void start(Activity activity, Intent intent) {
		activity.startActivity(intent);
		if (Build.VERSION.SDK_INT < 34) {
			activity.overridePendingTransition(R.anim.editor_enter, R.anim.editor_hold);
		}
	}

	@Override protected void attachBaseContext(android.content.Context base) {
		super.attachBaseContext(AppLanguage.localized(base));
	}

	@Override protected void onCreate(Bundle saved) {
		super.onCreate(saved);
		Theme.apply(this);
		boolean managing = getIntent().getBooleanExtra(LIST, false);
		JSONObject snapshot = null;
		if (!managing) {
			String raw = getIntent().getStringExtra(SNAPSHOT);
			if (raw == null) {
				finish();
				return;
			}
			try {
				snapshot = new JSONObject(raw);
			} catch (JSONException e) {
				finish();
				return;
			}
		}
		int index = getIntent().getIntExtra(INDEX, -1);
		setTitle(managing ? R.string.bypass_title
				: index < 0 ? R.string.bypass_add : R.string.bypass_edit_title);
		LinearLayout page = new LinearLayout(this);
		page.setOrientation(LinearLayout.VERTICAL);
		page.setBackgroundColor(Theme.surface);
		page.setFitsSystemWindows(true);
		LinearLayout bar = new LinearLayout(this);
		bar.setGravity(Gravity.CENTER_VERTICAL);
		bar.setPadding(dp(8), dp(8), dp(12), dp(8));
		ImageView back = icon(R.drawable.ic_chevron, R.string.bypass_back);
		back.setRotation(180);
		back.setOnClickListener(v -> onBackPressed());
		bar.addView(back);
		TextView title = Ui.label(this, getTitle(), 21f, Theme.text);
		title.setTypeface(null, android.graphics.Typeface.BOLD);
		title.setPadding(dp(6), 0, dp(6), 0);
		bar.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
		if (managing) {
			ImageView reload = icon(R.drawable.ic_refresh, R.string.refresh);
			reload.setOnClickListener(v -> list.load());
			bar.addView(reload);
		}
		page.addView(bar);

		ScrollView scroll = new ScrollView(this);
		scroll.setClipToPadding(false);
		scroll.setPadding(dp(20), dp(12), dp(20), dp(20));
		LinearLayout rows = new LinearLayout(this);
		rows.setOrientation(LinearLayout.VERTICAL);
		scroll.addView(rows);
		page.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
		if (managing) {
			list = BypassScreen.mountList(this, rows);
		} else {
			TextView save = Ui.button(this, getString(R.string.bypass_save), true);
			LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, dp(54));
			lp.setMargins(dp(20), dp(12), dp(20), dp(16));
			page.addView(save, lp);
			editor = BypassScreen.mountEditor(this, rows, save, snapshot, index);
			if (editor == null) {
				finish();
				return;
			}
		}
		setContentView(page);
		if (Build.VERSION.SDK_INT >= 34) {
			overrideActivityTransition(OVERRIDE_TRANSITION_OPEN, R.anim.editor_enter, R.anim.editor_hold);
			overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, R.anim.editor_hold, R.anim.editor_exit);
		}
	}

	@SuppressWarnings("deprecation")
	@Override public void onBackPressed() {
		if (editor != null) editor.back();
		else finish();
	}

	private final Handler main = new Handler(Looper.getMainLooper());
	private StatusMonitor statusWatch;
	private String lastVersion;

	@Override protected void onResume() {
		super.onResume();
		if (list == null) return;
		lastVersion = null;
		list.load();
		statusWatch = new StatusMonitor(main, new StatusMonitor.Listener() {
			@Override public void updated(JSONObject status) {
				String version = status.optString("session") + ":" + status.optString("bypassScope") +
						":" + status.optLong("bypassGeneration") + ":" + status.optString("daemon");
				if (version.equals(lastVersion)) return;
				lastVersion = version;
				list.load();
			}
			@Override public void failed(Exception error) { list.load(); }
		});
		statusWatch.start();
	}

	@Override protected void onPause() {
		if (statusWatch != null) { statusWatch.stop(); statusWatch = null; }
		super.onPause();
	}

	@SuppressWarnings("deprecation")
	@Override public void finish() {
		super.finish();
		if (Build.VERSION.SDK_INT < 34) {
			overridePendingTransition(R.anim.editor_hold, R.anim.editor_exit);
		}
	}

	private int dp(int value) { return Ui.dp(this, value); }

	private ImageView icon(int image, int label) {
		ImageView v = new ImageView(this);
		v.setImageResource(image);
		v.setColorFilter(Theme.text);
		v.setContentDescription(getString(label));
		v.setPadding(dp(12), dp(12), dp(12), dp(12));
		v.setBackground(Ui.press(this, 24));
		v.setLayoutParams(new LinearLayout.LayoutParams(dp(48), dp(48)));
		return v;
	}
}
