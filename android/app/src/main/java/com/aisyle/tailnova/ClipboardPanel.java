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
import java.util.List;
import java.util.ArrayList;
import android.net.Uri;

final class ClipboardPanel {
	private final Activity activity;
	private final Runnable started;
	private final Supplier<List<Api.Peer>> targets;
	private final Supplier<String> account, session;
	private final java.util.function.IntSupplier selectedCount;
	private final BiConsumer<List<Uri>, Boolean> files;
	private String sharedText;

	ClipboardPanel(Activity activity, Supplier<String> account, Supplier<String> session, Supplier<List<Api.Peer>> targets,
			java.util.function.IntSupplier selectedCount, BiConsumer<List<Uri>, Boolean> files, Runnable started) {
		this.activity = activity;
		this.started = started;
		this.targets = targets;
		this.account = account; this.session = session; this.selectedCount = selectedCount;
		this.files = files;
	}

	private int dp(int value) { return Ui.dp(activity, value); }
	private void toast(String text) { Snack.show(activity, text); }

	private EditText clipInput;
	private final java.util.Map<SendService.Job, String> submitted = new java.util.HashMap<>();

	void attach(LinearLayout panel) {
		if (clipInput == null) {
			clipInput = new EditText(activity);
			clipInput.setSaveEnabled(false);
			clipInput.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
			clipInput.setImeOptions(android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
			clipInput.setInputType(android.text.InputType.TYPE_CLASS_TEXT
					| android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE
					| android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
			clipInput.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(ClipRequest.LIMIT)});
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

	String draftText() { return clipInput == null ? sharedText : clipInput.getText().toString(); }
	void restoreDraft(String text) { sharedText = text; }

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
				if (value.length() > ClipRequest.LIMIT) { toast(activity.getString(R.string.clip_size)); return; }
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
		List<Api.Peer> selected = targets.get();
		if (selected.isEmpty() || account.get().isEmpty()) {
			toast(activity.getString(R.string.send_no_eligible_text));
			return;
		}
		String text = clipInput.getText().toString();
		if (!ClipRequest.validText(text)) {
			toast(activity.getString(R.string.clip_size));
			return;
		}
		SendService.Job job = SendService.text(activity, account.get(), session.get(), selected, text);
		if (job == null) {
			toast(activity.getString(R.string.send_queue_full));
			return;
		}
		int skipped = selectedCount.getAsInt() - selected.size();
		if (skipped > 0) toast(activity.getString(R.string.send_skipped_targets, skipped));
		submitted.put(job, text);
		started.run();
	}

	void reconcile() {
		submitted.entrySet().removeIf(entry -> {
			SendService.Job job = entry.getKey();
			if (!job.state.finished) return false;
			if (job.state.success && job.account.equals(account.get()) && job.session.equals(session.get())
					&& clipInput != null && entry.getValue().contentEquals(clipInput.getText())) clipInput.setText("");
			return true;
		});
	}
}
