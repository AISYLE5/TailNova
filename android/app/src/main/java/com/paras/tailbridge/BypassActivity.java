// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.Activity;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONException;
import org.json.JSONObject;

/** The editor opens from the Bypass tab and returns there on Android Back. */
public final class BypassActivity extends Activity {
	private static final String INDEX = "index";
	private static final String SNAPSHOT = "snapshot";

	@SuppressWarnings("deprecation")
	static void open(Activity activity, int index, JSONObject snapshot) {
		activity.startActivity(new Intent(activity, BypassActivity.class).putExtra(INDEX, index)
				.putExtra(SNAPSHOT, snapshot.toString()));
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
		String raw = getIntent().getStringExtra(SNAPSHOT);
		if (raw == null) {
			finish();
			return;
		}
		JSONObject snapshot;
		try {
			snapshot = new JSONObject(raw);
		} catch (JSONException e) {
			finish();
			return;
		}
		int index = getIntent().getIntExtra(INDEX, -1);
		setTitle(index < 0 ? R.string.bypass_add : R.string.bypass_edit_title);
		LinearLayout page = new LinearLayout(this);
		page.setOrientation(LinearLayout.VERTICAL);
		page.setBackgroundColor(Theme.surface);
		page.setFitsSystemWindows(true);
		LinearLayout bar = new LinearLayout(this);
		bar.setGravity(Gravity.CENTER_VERTICAL);
		bar.setPadding(dp(8), dp(8), dp(12), dp(8));
		ImageView back = icon(R.drawable.ic_chevron, R.string.bypass_back);
		back.setRotation(180);
		back.setOnClickListener(v -> finish());
		bar.addView(back);
		TextView title = Ui.label(this, getTitle(), 21f, Theme.text);
		title.setTypeface(null, android.graphics.Typeface.BOLD);
		title.setPadding(dp(6), 0, dp(6), 0);
		bar.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
		page.addView(bar);

		ScrollView scroll = new ScrollView(this);
		scroll.setClipToPadding(false);
		scroll.setPadding(dp(20), dp(12), dp(20), dp(20));
		LinearLayout rows = new LinearLayout(this);
		rows.setOrientation(LinearLayout.VERTICAL);
		scroll.addView(rows);
		page.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
		TextView save = Ui.button(this, getString(R.string.bypass_save), true);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, dp(54));
		lp.setMargins(dp(20), dp(12), dp(20), dp(16));
		page.addView(save, lp);
		if (!BypassScreen.mountEditor(this, rows, save, snapshot, index)) {
			finish();
			return;
		}
		setContentView(page);
		if (Build.VERSION.SDK_INT >= 34) {
			overrideActivityTransition(OVERRIDE_TRANSITION_OPEN, R.anim.editor_enter, R.anim.editor_hold);
			overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, R.anim.editor_hold, R.anim.editor_exit);
		}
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
