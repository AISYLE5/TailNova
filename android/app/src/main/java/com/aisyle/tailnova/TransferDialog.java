// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

/** One card for preparation, actual transfer, confirmation and cancellation. */
final class TransferDialog {
	private final Activity a;
	private final Sheet sheet;
	private final TextView title, sub, detail, bytes, action, minimize;
	private final ProgressBar bar;
	private boolean finished;

	TransferDialog(Activity a, SendService.Job job, Runnable background) {
		this.a = a;
		sheet = Sheet.card(a);
		LinearLayout column = new LinearLayout(a);
		column.setOrientation(LinearLayout.VERTICAL);
		title = line(17, Theme.text);
		title.setTypeface(null, android.graphics.Typeface.BOLD);
		title.setText(R.string.send_progress_title);
		column.addView(title);
		sub = line(14, Theme.text2);
		sub.setText(job.state.label);
		column.addView(sub);
		bar = new ProgressBar(a, null, android.R.attr.progressBarStyleHorizontal);
		bar.setMax(100);
		bar.setIndeterminateTintList(ColorStateList.valueOf(Theme.accent));
		bar.setProgressTintList(ColorStateList.valueOf(Theme.accent));
		bar.setIndeterminate(true);
		LinearLayout.LayoutParams progress = new LinearLayout.LayoutParams(-1, Sheet.dp(a, 12));
		progress.topMargin = Sheet.dp(a, 14);
		column.addView(bar, progress);
		bytes = line(12, Theme.text2);
		bytes.setVisibility(View.GONE);
		column.addView(bytes);
		detail = line(12, Theme.hint);
		detail.setVisibility(View.GONE);
		column.addView(detail);
		action = Ui.tonal(a, a.getString(R.string.send_cancel));
		action.setMinimumHeight(Sheet.dp(a, 48));
		LinearLayout.LayoutParams button = new LinearLayout.LayoutParams(-1, -2);
		button.topMargin = Sheet.dp(a, 18);
		column.addView(action, button);
		action.setOnClickListener(v -> {
			if (finished) sheet.dismiss();
			else job.requestCancel();
		});
		minimize = Ui.tonal(a, a.getString(R.string.send_background));
		minimize.setMinimumHeight(Sheet.dp(a, 48));
		LinearLayout.LayoutParams secondary = new LinearLayout.LayoutParams(-1, -2);
		secondary.topMargin = Sheet.dp(a, 8);
		column.addView(minimize, secondary);
		minimize.setOnClickListener(v -> background.run());
		sheet.add(column);
		sheet.locked().show();
	}

	private TextView line(float size, int color) {
		TextView view = new TextView(a);
		view.setTextSize(size);
		view.setTextColor(color);
		view.setGravity(Gravity.CENTER);
		view.setPadding(0, Sheet.dp(a, 7), 0, 0);
		view.setIncludeFontPadding(false);
		view.setLineSpacing(Sheet.dp(a, 3), 1f);
		return view;
	}

	void render(SendService.State state) {
		if (finished) return;
		title.setText(state.heading);
		show(sub, state.label);
		show(detail, state.detail);
		if (state.finished) {
			finished = true;
			bar.setVisibility(View.GONE);
			bytes.setVisibility(View.GONE);
			minimize.setVisibility(View.GONE);
			action.setEnabled(true);
			action.setAlpha(1f);
			if (state.success) {
				action.setVisibility(View.GONE);
				new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(sheet::dismiss, 1000);
			} else action.setText(android.R.string.ok);
			return;
		}
		bar.setIndeterminate(state.total < 0);
		if (state.total >= 0) bar.setProgress(state.percent());
		show(bytes, state.byteLine(a));
		action.setEnabled(state.heading != R.string.send_cancelling);
		action.setAlpha(action.isEnabled() ? 1f : 0.55f);
	}

	private static void show(TextView view, String text) {
		view.setText(text);
		view.setVisibility(text == null || text.isEmpty() ? View.GONE : View.VISIBLE);
	}

	void dismiss() { sheet.dismiss(); }
}
