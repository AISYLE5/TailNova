// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Activity;
import android.view.Gravity;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONObject;
import java.util.List;
import java.util.ArrayList;

/** Rule UI shared by the standalone manager and its editor. */
final class BypassScreen {
	private final Activity activity;
	private final LinearLayout rows;
	private final TextView action;
	private final TextView statusLabel;
	private final boolean editing;
	private String wifi;
	private List<String> lines;
	private boolean loading, saving, paused;
	private JSONObject lastState;
	private String renderedState;
	private final List<RuleRow> ruleRows = new ArrayList<>();
	private TextView warningLabel;

	private final class RuleRow {
		BypassRule rule;
		final Ui.Toggle toggle;
		final TextView state;
		RuleRow(BypassRule rule, Ui.Toggle toggle, TextView state) {
			this.rule = rule;
			this.toggle = toggle;
			this.state = state;
		}
		void update(BypassRule current) {
			rule = current;
			boolean valid = current.validFields();
			toggle.setChecked(current.enabled);
			toggle.setEnabled(valid && !loading && !saving);
			toggle.setAlpha(valid ? 1f : 0.55f);
			int label = !valid ? R.string.bypass_rule_invalid : !current.enabled ? R.string.bypass_disabled
					: paused ? R.string.bypass_paused : 0;
			String text = label == 0 ? "" : getString(label);
			if (!android.text.TextUtils.equals(state.getText(), text)) state.setText(text);
			state.setTextColor(valid ? Theme.text2 : Theme.error);
			state.setVisibility(label == 0 ? View.GONE : View.VISIBLE);
		}
	}

	private BypassScreen(Activity activity, LinearLayout rows, TextView action,
			TextView statusLabel, boolean editing) {
		this.activity = activity;
		this.rows = rows;
		this.action = action;
		this.statusLabel = statusLabel;
		this.editing = editing;
	}

	static BypassScreen mountList(Activity activity, LinearLayout page) {
		LinearLayout rows = new LinearLayout(activity);
		rows.setOrientation(LinearLayout.VERTICAL);
		TextView action = Ui.tonal(activity, activity.getString(R.string.bypass_add));
		TextView status = Ui.label(activity, "", 13f, Theme.text2);
		BypassScreen screen = new BypassScreen(activity, rows, action, status, false);

		LinearLayout header = new LinearLayout(activity);
		header.setGravity(Gravity.CENTER_VERTICAL);
		header.setPadding(0, screen.dp(8), 0, screen.dp(10));
		status.setPaddingRelative(screen.dp(8), 0, screen.dp(8), 0);
		header.addView(status, new LinearLayout.LayoutParams(0, -2, 1));
		action.setMinHeight(screen.dp(48));
		action.setPadding(screen.dp(14), screen.dp(6), screen.dp(14), screen.dp(6));
		header.addView(action, new LinearLayout.LayoutParams(-2, -2));
		page.addView(header);
		page.addView(rows);

		action.setOnClickListener(v -> screen.edit(-1));
		screen.setBusy(true);
		screen.showListMessage(R.string.bypass_loading, null, false);
		return screen;
	}

	static boolean mountEditor(Activity activity, LinearLayout rows, TextView action,
			JSONObject snapshot, int index) {
		BypassScreen screen = new BypassScreen(activity, rows, action, null, true);
		screen.bind(snapshot);
		if (index < -1 || index >= screen.lines.size()) return false;
		screen.editor(index);
		return true;
	}

	private String getString(int resId, Object... args) {
		return args.length == 0 ? activity.getString(resId) : activity.getString(resId, args);
	}

	private void setBusy(boolean busy) {
		action.setEnabled(!busy);
		action.setAlpha(busy ? 0.45f : 1f);
		for (RuleRow row : ruleRows) row.toggle.setEnabled(!busy && row.rule.validFields());
	}

	void load() {
		if (loading || saving) return;
		loading = true;
		setBusy(true);
		new Thread(() -> {
			try {
				JSONObject state = Api.bypass();
				activity.runOnUiThread(() -> {
					loading = false;
					if (activity.isFinishing() || activity.isDestroyed()) return;
					render(state);
					setBusy(false);
				});
			} catch (Exception e) {
				activity.runOnUiThread(() -> {
					loading = false;
					if (activity.isFinishing() || activity.isDestroyed()) return;
					showListMessage(R.string.bypass_read_failed, errorText(e), true);
				});
			}
		}, "bypass-read").start();
	}

	private void bind(JSONObject state) {
		lastState = state;
		wifi = state.optString("wifi");
		String config = state.optString("config");
		lines = BypassRule.lines(config);
		paused = BypassRule.paused(config);
	}

	private void edit(int index) {
		if (saving || !action.isEnabled()) return;
		BypassActivity.open(activity, index, lastState);
	}

	private void save(String next) {
		if (saving || !action.isEnabled()) {
			if (!editing) {
				renderedState = null;
				render(lastState);
			}
			return;
		}
		saving = true;
		setBusy(true);
		final String expected = lastState.optString("config");
		new Thread(() -> {
			try {
				JSONObject result = Api.saveBypass(next, expected);
				activity.runOnUiThread(() -> {
					if (activity.isFinishing() || activity.isDestroyed()) return;
					saving = false;
					if (editing) { activity.finish(); return; }
					setBusy(false);
					render(result);
				});
			} catch (Exception e) {
				activity.runOnUiThread(() -> {
					if (activity.isFinishing() || activity.isDestroyed()) return;
					saving = false;
					setBusy(false);
					if (!editing) {
						renderedState = null;
						load();
					}
					Sheet.info(activity, getString(R.string.bypass_failed), errorText(e));
				});
			}
		}, "bypass-save").start();
	}

	private int dp(int value) { return Ui.dp(activity, value); }
	private void toast(String message) { Snack.show(activity, message); }
	private String errorText(Exception e) {
		if ("config-changed".equals(e.getMessage())) return getString(R.string.bypass_changed);
		if (e instanceof Root.Denied) return getString(R.string.err_root);
		return e.getMessage() == null ? getString(R.string.unknown_error) : e.getMessage();
	}


	private LinearLayout col() {
		LinearLayout view = new LinearLayout(activity);
		view.setOrientation(LinearLayout.VERTICAL);
		return view;
	}


	private void showListMessage(int title, String detail, boolean retryable) {
		rows.removeAllViews();
		ruleRows.clear();
		warningLabel = null;
		if (retryable) {
			renderedState = null;
			statusLabel.setText("");
		}
		LinearLayout panel = col();
		panel.setBackground(Ui.rounded(activity, Theme.surfaceContainerLow, 20));
		panel.setPadding(dp(16), dp(16), dp(16), dp(16));
		TextView heading = Ui.label(activity, getString(title), 16f,
				retryable ? Theme.error : Theme.text);
		heading.setTypeface(null, android.graphics.Typeface.BOLD);
		panel.addView(heading);
		if (detail != null && !detail.isEmpty()) {
			TextView sub = Ui.label(activity, detail, 13f, Theme.text2);
			sub.setPadding(0, dp(6), 0, 0);
			sub.setLineSpacing(dp(3), 1f);
			panel.addView(sub);
		}
		if (retryable) {
			TextView retry = Ui.tonal(activity, getString(R.string.retry));
			retry.setOnClickListener(v -> load());
			LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
			lp.topMargin = dp(12);
			panel.addView(retry, lp);
		}
		rows.addView(panel);
	}

	private void render(JSONObject state) {
		bind(state);
		String error = state.optString("error");
		String signature = state.optString("config") + "\u0000" + error + "\u0000"
				+ state.optInt("active") + ":" + state.optInt("total");
		String count = error.isEmpty() ? getString(R.string.bypass_status, state.optInt("active"), state.optInt("total")) : "";
		if (!android.text.TextUtils.equals(statusLabel.getText(), count)) statusLabel.setText(count);

		// The normal switch operation changes enabled, not the rule's layout.
		// Keep the cards and animation alive even if the acknowledgement is identical.
		boolean same = !lines.isEmpty() && warningLabel != null && ruleRows.size() == lines.size();
		List<BypassRule> parsed = new ArrayList<>();
		for (int i = 0; i < lines.size(); i++) {
			BypassRule rule = BypassRule.from(lines.get(i));
			parsed.add(rule);
			if (same && !ruleRows.get(i).rule.sameDefinition(rule)) same = false;
		}
		String warning = !error.isEmpty() ? error : paused ? getString(R.string.bypass_pause_hint) : "";
		if (same) {
			updateWarning(warning);
			for (int i = 0; i < parsed.size(); i++) ruleRows.get(i).update(parsed.get(i));
			renderedState = signature;
			return;
		}
		if (signature.equals(renderedState)) return;
		renderedState = signature;
		rows.removeAllViews();
		ruleRows.clear();
		warningLabel = null;
		if (lines.isEmpty()) {
			if (!error.isEmpty()) showListMessage(R.string.bypass_read_failed, error, true);
			else showListMessage(R.string.bypass_empty_title, getString(R.string.bypass_empty), false);
			return;
		}

		warningLabel = Ui.label(activity, "", 13f, Theme.warn);
		warningLabel.setPadding(dp(4), dp(3), dp(4), 0);
		rows.addView(warningLabel);
		updateWarning(warning);
		for (int i = 0; i < parsed.size(); i++) addRuleCard(i, parsed.get(i));
	}

	private void updateWarning(String warning) {
		if (!android.text.TextUtils.equals(warningLabel.getText(), warning)) warningLabel.setText(warning);
		warningLabel.setVisibility(warning.isEmpty() ? View.GONE : View.VISIBLE);
	}

	private void addRuleCard(int index, BypassRule r) {
		LinearLayout card = col();
		card.setPadding(dp(14), dp(6), dp(12), dp(10));
		card.setBackground(Ui.groupedRow(activity, index == 0, index == lines.size() - 1));
		LinearLayout top = new LinearLayout(activity);
		top.setGravity(Gravity.CENTER_VERTICAL);

		TextView address = Ui.label(activity, r.destination, 17f, Theme.text);
		address.setTypeface(null, android.graphics.Typeface.BOLD);
		address.setTextDirection(View.TEXT_DIRECTION_LTR);
		top.addView(address, new LinearLayout.LayoutParams(0, -2, 1));
		boolean valid = r.validFields();
		Ui.Toggle sw = Ui.toggle(activity, r.enabled);
		sw.setContentDescription(getString(R.string.bypass_enabled) + " " + r.destination);
		TextView ruleStatus = Ui.label(activity, "", 12f, Theme.text2);
		ruleStatus.setTypeface(null, android.graphics.Typeface.BOLD);
		ruleStatus.setPadding(0, dp(7), 0, 0);
		RuleRow bound = new RuleRow(r, sw, ruleStatus);
		ruleRows.add(bound);
		sw.setOnCheckedChangeListener(on -> {
			BypassRule rule = bound.rule;
			if (saving || !action.isEnabled() || !rule.validFields()) {
				sw.setChecked(rule.enabled);
				return;
			}
			save(BypassRule.config(BypassRule.changed(lines, index, rule.enabled(on)), paused));
		});
		top.addView(sw);
		card.addView(top);

		if (valid) {
			addRuleDetail(card, R.string.bypass_rule_traffic,
					r.protocol.toUpperCase(java.util.Locale.ROOT) + "  " + r.ports.replace(",", ", "));
			addRuleDetail(card, R.string.bypass_rule_egress, r.device);
			if (!r.subnet.isEmpty()) addRuleDetail(card, R.string.bypass_rule_scope, r.subnet);
		}

		card.addView(ruleStatus);
		bound.update(r);
		card.setFocusable(true);
		card.setOnClickListener(v -> edit(index));

		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
		if (index == 0) lp.topMargin = dp(8);
		rows.addView(card, lp);
	}

	private void addRuleDetail(LinearLayout card, int label, String value) {
		TextView detail = Ui.label(activity, getString(label, value), 13f, Theme.text2);
		detail.setPadding(0, dp(3), 0, 0);
		card.addView(detail);
	}

	private void selectProtocol(android.widget.RadioGroup group, int id) {
		for (int i = 0; i < group.getChildCount(); i++) {
			TextView choice = (TextView) group.getChildAt(i);
			boolean selected = choice.getId() == id;
			choice.setTextColor(selected ? Theme.onSecondaryContainer : Theme.text2);
			choice.setTypeface(null, selected ? android.graphics.Typeface.BOLD : android.graphics.Typeface.NORMAL);
			choice.setBackground(selected ? Ui.rounded(activity, Theme.secondaryContainer, 999)
					: Ui.press(activity, 999));
		}
	}

	private LinearLayout editorSection(LinearLayout form, int title) {
		LinearLayout section = col();
		section.setPadding(dp(14), dp(12), dp(14), dp(14));
		section.setBackground(Ui.rounded(activity, Theme.surfaceContainer, 20));
		TextView heading = Ui.label(activity, getString(title), 15f, Theme.text);
		heading.setTypeface(null, android.graphics.Typeface.BOLD);
		section.addView(heading);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
		lp.topMargin = dp(12);
		form.addView(section, lp);
		return section;
	}

	private EditText field(LinearLayout form, int label, String hint, String value) {
		TextView title = Ui.label(activity, getString(label), 13f, Theme.text2);
		title.setPadding(0, dp(10), 0, dp(5));
		form.addView(title);
		EditText input = new EditText(activity);
		input.setSingleLine(true);
		input.setHint(hint);
		input.setContentDescription(getString(label));
		input.setTextColor(Theme.text);
		input.setHintTextColor(Theme.hint);
		input.setTextSize(15f);
		input.setPadding(dp(14), 0, dp(14), 0);
		input.setBackground(Ui.fieldBg(activity));
		input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
				| android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
		input.setText(value);
		form.addView(input, new LinearLayout.LayoutParams(-1, dp(48)));
		return input;
	}

	private void showFieldError(EditText field, int message) {
		field.requestFocus();
		field.setError(getString(message));
	}

	private void editor(int index) {
		BypassRule r = index < 0 ? new BypassRule("", "", "", "tcp", "")
				: BypassRule.from(lines.get(index));
		LinearLayout form = rows;
		LinearLayout match = editorSection(form, R.string.bypass_editor_match);
		EditText dst = field(match, R.string.bypass_dest, "192.168.1.0/24", r.destination);
		TextView protocolLabel = Ui.label(activity, getString(R.string.bypass_editor_protocol), 13f, Theme.text2);
		protocolLabel.setPadding(0, dp(10), 0, dp(5));
		match.addView(protocolLabel);
		android.widget.RadioGroup protocols = new android.widget.RadioGroup(activity);
		protocols.setOrientation(LinearLayout.HORIZONTAL);
		protocols.setPadding(dp(4), dp(4), dp(4), dp(4));
		protocols.setBackground(Ui.outlined(activity, Theme.field, Theme.hairline, 999, 1));
		protocols.setOnCheckedChangeListener(this::selectProtocol);
		for (String name : new String[]{"TCP", "UDP"}) {
			android.widget.RadioButton choice = new android.widget.RadioButton(activity);
			choice.setId(View.generateViewId());
			choice.setText(name);
			choice.setButtonDrawable(null);
			choice.setGravity(Gravity.CENTER);
			choice.setPadding(0, 0, 0, 0);
			protocols.addView(choice, new android.widget.RadioGroup.LayoutParams(0, dp(40), 1));
			if (name.equalsIgnoreCase(r.protocol)) protocols.check(choice.getId());
		}
		selectProtocol(protocols, protocols.getCheckedRadioButtonId());
		match.addView(protocols);
		EditText ports = field(match, R.string.bypass_ports, "80,443", r.ports);

		LinearLayout egress = editorSection(form, R.string.bypass_editor_egress);
		EditText dev = field(egress, R.string.bypass_device, "wlan0 / tun0", r.device);
		EditText scope = field(egress, R.string.bypass_scope, wifi.isEmpty()
				? "192.168.1.0/24" : getString(R.string.bypass_current, wifi), r.subnet);
		if (index >= 0) {
			TextView remove = Ui.label(activity, getString(R.string.bypass_delete_rule), 14f, Theme.primary);
			remove.setGravity(Gravity.CENTER);
			remove.setBackground(Ui.press(activity, 16));
			remove.setOnClickListener(v -> {
				if (saving) return;
				String current = lines.get(index);
				Sheet.confirm(activity, getString(R.string.bypass_confirm), current,
						getString(R.string.bypass_delete), () -> {
							if (!activity.isFinishing() && !activity.isDestroyed() && !saving && index < lines.size()
									&& current.equals(lines.get(index))) {
								save(BypassRule.config(BypassRule.changed(lines, index, null), paused));
							}
						});
			});
			form.addView(Ui.spacer(activity, 10));
			form.addView(remove, new LinearLayout.LayoutParams(-1, dp(48)));
		}
		action.setOnClickListener(v -> {
			if (saving) return;
			int selected = protocols.getCheckedRadioButtonId();
			String protocol = selected == -1 ? "" : selected == protocols.getChildAt(0).getId() ? "tcp" : "udp";
			BypassRule candidate = new BypassRule(dst.getText().toString(), dev.getText().toString(),
					scope.getText().toString(), protocol, ports.getText().toString(), r.enabled);
			switch (candidate.invalidField()) {
				case DESTINATION: showFieldError(dst, R.string.bypass_bad_destination); return;
				case DEVICE: showFieldError(dev, R.string.bypass_bad_device); return;
				case SCOPE: showFieldError(scope, R.string.bypass_bad_scope); return;
				case PORTS: showFieldError(ports, R.string.bypass_bad_ports); return;
				case PROTOCOL: toast(getString(R.string.bypass_invalid)); return;
				case NONE: break;
			}
			save(BypassRule.config(BypassRule.changed(lines, index, candidate), paused));
		});
	}
}
