// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.Activity;
import android.os.Handler;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.function.Supplier;

final class ClipboardPanel {
	private final Activity activity;
	private final Handler ui;
	private final Supplier<Api.Peer> target;

	ClipboardPanel(Activity activity, Handler ui, Supplier<Api.Peer> target) {
		this.activity = activity;
		this.ui = ui;
		this.target = target;
	}

	private int dp(int value) { return Ui.dp(activity, value); }
	private void toast(String text) { Snack.show(activity, text); }

	private EditText clipInput;
	private boolean clipSending;

	void attach(LinearLayout panel) {
		if (clipInput == null) {
			clipInput = new EditText(activity);
			clipInput.setSaveEnabled(false);
			clipInput.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
			clipInput.setImeOptions(android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
			clipInput.setInputType(android.text.InputType.TYPE_CLASS_TEXT
					| android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE
					| android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
			clipInput.setMinLines(2);
			clipInput.setMaxLines(6);
			clipInput.setGravity(Gravity.TOP | Gravity.START);
			clipInput.setPadding(dp(16), dp(12), dp(16), dp(12));
			clipInput.setHint(R.string.clip_hint);
		}
		if (clipInput.getParent() != null) ((ViewGroup) clipInput.getParent()).removeView(clipInput);
		clipInput.setTextColor(Theme.text);
		clipInput.setHintTextColor(Theme.hint);
		clipInput.setBackground(Ui.cardBg(activity));
		LinearLayout.LayoutParams inputLp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		inputLp.topMargin = dp(14);
		panel.addView(clipInput, inputLp);
		LinearLayout buttons = new LinearLayout(activity);
		TextView paste = Ui.tonal(activity, activity.getString(R.string.clip_paste));
		paste.setBackground(Ui.groupedRow(activity, true, true));
		paste.setOnClickListener(v -> pasteClipboard());
		TextView send = Ui.tonal(activity, activity.getString(R.string.clip_send));
		send.setBackground(Ui.primaryButton(activity, true));
		send.setTextColor(Theme.onPrimary);
		send.setOnClickListener(v -> sendClipboard());
		buttons.setBaselineAligned(false);
		for (View button : new View[]{paste, send}) {
			button.setMinimumHeight(dp(48));
			LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
			lp.topMargin = dp(12);
			if (button == send) lp.setMarginStart(dp(14));
			buttons.addView(button, lp);
		}
		panel.addView(buttons);
	}

	private void pasteClipboard() {
		try {
			android.content.ClipboardManager manager = activity.getSystemService(android.content.ClipboardManager.class);
			android.content.ClipData data = manager.getPrimaryClip();
			CharSequence value = data == null || data.getItemCount() == 0 ? null : data.getItemAt(0).getText();
			if (value != null && value.length() > 0) {
				String text = value.toString();
				if (!ClipRequest.validText(text)) {
					toast(activity.getString(R.string.clip_size));
					return;
				}
				clipInput.setText(text);
				clipInput.setSelection(text.length());
				return;
			}
		} catch (SecurityException ignored) { }
		toast(activity.getString(R.string.clip_empty));
	}

	private void sendClipboard() {
		if (clipSending) return;
		Api.Peer pc = target.get();
		if (pc == null || !pc.online || !"windows".equalsIgnoreCase(pc.os)) {
			toast(activity.getString(R.string.clip_choose));
			return;
		}
		String text = clipInput.getText().toString();
		if (!ClipRequest.validText(text)) {
			toast(activity.getString(R.string.clip_size));
			return;
		}
		clipSending = true;
		new Thread(() -> {
			String id;
			try {
				id = ClipSubmit.enqueue(pc.id, text);
			} catch (Exception error) {
				ui.post(() -> {
					clipSending = false;
					toast(activity.getString(error instanceof ClipSubmit.Busy ? R.string.clip_busy : R.string.clip_failed));
				});
				return;
			}
			ui.post(() -> {
				clipSending = false;
				toast(activity.getString(R.string.clip_queued));
			});
			waitForResult(id, text);
		}, "tailbridge-clip-submit").start();
	}

	private void waitForResult(String id, String text) {
		long until = SystemClock.elapsedRealtime() + 360_000;
		while (!activity.isDestroyed() && !activity.isFinishing() && SystemClock.elapsedRealtime() < until) {
			try {
				String result = ClipSubmit.status(id);
				if ("pending".equals(result)) continue;
				boolean written = "done 1".equals(result);
				ui.post(() -> {
					if (activity.isDestroyed() || activity.isFinishing()) return;
					if (written && text.contentEquals(clipInput.getText())) clipInput.setText("");
					toast(activity.getString(written ? R.string.clip_result : R.string.clip_failed));
				});
				return;
			} catch (Exception unavailable) {
				SystemClock.sleep(2000);
			}
		}
		ui.post(() -> {
			if (!activity.isDestroyed() && !activity.isFinishing()) toast(activity.getString(R.string.clip_failed));
		});
	}
}
