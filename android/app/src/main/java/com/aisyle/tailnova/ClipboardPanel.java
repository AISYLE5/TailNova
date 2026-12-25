// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Activity;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.function.Supplier;
import java.util.function.BiConsumer;
import java.util.function.Consumer;
import java.util.List;
import java.util.ArrayList;
import android.net.Uri;

final class ClipboardPanel {
	private final Activity activity;
	private final Consumer<SendService.Job> started;
	private final Supplier<List<Api.Peer>> targets;
	private final BiConsumer<List<Uri>, Boolean> files;
	private String sharedText;

	ClipboardPanel(Activity activity, Supplier<List<Api.Peer>> targets, BiConsumer<List<Uri>, Boolean> files, Consumer<SendService.Job> started) {
		this.activity = activity;
		this.started = started;
		this.targets = targets;
		this.files = files;
	}

	private int dp(int value) { return Ui.dp(activity, value); }
	private void toast(String text) { Snack.show(activity, text); }

	private EditText clipInput;
	private TextView sendButton;
	private SendService.Job submitted;
	private String submittedText;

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
		if (sharedText != null) {
			clipInput.setText(sharedText);
			sharedText = null;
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
		sendButton = send;
		updateLabel();
		send.setBackground(Ui.primaryButton(activity, true));
		send.setTextColor(Theme.primary);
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

	void updateLabel() {
		if (sendButton == null) return;
		int count = targets.get().size();
		sendButton.setText(count > 1 ? activity.getString(R.string.clip_send_n, count) : activity.getString(R.string.clip_send));
	}

	void acceptSharedText(String text) {
		if (text == null || text.trim().isEmpty()) return;
		if (!ClipRequest.validText(text)) { toast(activity.getString(R.string.clip_size)); return; }
		if (clipInput == null) sharedText = text;
		else { clipInput.setText(text); clipInput.setSelection(text.length()); }
	}

	private void pasteClipboard() {
		try {
			android.content.ClipboardManager manager = activity.getSystemService(android.content.ClipboardManager.class);
			android.content.ClipData data = manager.getPrimaryClip();
			if (data != null) {
				List<Uri> uris = new ArrayList<>();
				for (int i = 0; i < data.getItemCount(); i++) {
					Uri uri = data.getItemAt(i).getUri();
					if (uri != null && "content".equals(uri.getScheme())) uris.add(uri);
				}
				if (!uris.isEmpty()) {
					files.accept(uris, data.getDescription().hasMimeType("image/*"));
					return;
				}
			}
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
		if (SendService.busy()) { started.accept(SendService.current()); return; }
		List<Api.Peer> selected = targets.get();
		boolean eligible = false;
		for (Api.Peer peer : selected) if (peer.online && ClipRequest.clipboardPeer(peer.os)) eligible = true;
		if (!eligible) {
			toast(activity.getString(R.string.clip_choose));
			return;
		}
		String text = clipInput.getText().toString();
		if (!ClipRequest.validText(text)) {
			toast(activity.getString(R.string.clip_size));
			return;
		}
		SendService.Job job = SendService.text(activity, selected, text);
		if (job == null) {
			toast(activity.getString(R.string.send_background_unavailable));
			return;
		}
		submitted = job;
		submittedText = text;
		started.accept(job);
	}

	void complete(SendService.Job job, SendService.State state) {
		if (job != submitted) return;
		if (state.success && clipInput != null && submittedText != null && submittedText.contentEquals(clipInput.getText()))
			clipInput.setText("");
		submitted = null;
		submittedText = null;
	}
}
