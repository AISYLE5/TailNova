// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Activity;
import android.view.Gravity;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import java.util.List;
import java.util.ArrayList;
import java.util.Arrays;

/** Rule UI shared by the standalone manager and its editor. */
final class BypassScreen {
	private final Activity activity;
	private final LinearLayout rows;
	private final TextView action;
	private final TextView statusLabel;
	private final boolean editing;
	private org.json.JSONArray links, states;
	private java.util.function.BooleanSupplier dirty;
	private final List<JSONObject> lines = new ArrayList<>();
	private static final int MAX_RULES = 32;
	private boolean loading, saving, again;
	private JSONObject lastState;
	private String lastConfig = "";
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
		void update(BypassRule current, int index) {
			rule = current;
			boolean valid = current.validFields();
			toggle.setChecked(current.enabled);
			toggle.setEnabled(valid && canEdit() && !loading && !saving);
			toggle.setAlpha(valid ? 1f : 0.55f);
			String code = !valid ? "invalid" : !current.enabled ? "off" : stateCode(index);
			String text = stateText(code) + " · " + deviceLabel(current.device);
			MainActivity.setText(state, text);
			state.setTextColor(!valid ? Theme.error : code.equals("active") ? Theme.success : Theme.text2);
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
		status.setSingleLine();
		status.setEllipsize(android.text.TextUtils.TruncateAt.END);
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

	static BypassScreen mountEditor(Activity activity, LinearLayout rows, TextView action,
			JSONObject snapshot, int index) {
		BypassScreen screen = new BypassScreen(activity, rows, action, null, true);
		screen.bind(snapshot);
		if (!screen.canEdit() || index < -1 || index >= screen.lines.size()) return null;
		screen.editor(index);
		return screen;
	}

	private String getString(int resId, Object... args) {
		return args.length == 0 ? activity.getString(resId) : activity.getString(resId, args);
	}

	private boolean canEdit() { return lastState != null && !lastState.optBoolean("readOnly") && !lastState.optString("scope").isEmpty() && !lastState.optString("session").isEmpty(); }

	private void setBusy(boolean busy) {
		boolean editable = !busy && canEdit();
		boolean allowed = editable && (editing || lines.size() < MAX_RULES);
		action.setEnabled(allowed);
		action.setAlpha(allowed ? 1f : 0.45f);
		for (RuleRow row : ruleRows) row.toggle.setEnabled(editable && row.rule.validFields());
	}

	void load() {
		if (loading || saving) { again = true; return; }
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
					loadAgain();
				});
			} catch (Exception e) {
				activity.runOnUiThread(() -> {
					loading = false;
					if (activity.isFinishing() || activity.isDestroyed()) return;
					showListMessage(R.string.bypass_read_failed, errorText(e), true);
					loadAgain();
				});
			}
		}, "bypass-read").start();
	}

	private void loadAgain() {
		if (again && !loading && !saving && !editing) { again=false; load(); }
	}

	private void bind(JSONObject state) {
		lastState = state;
		links = state.optJSONArray("links");
		states = state.optJSONArray("states");
		String config = state.optString("config");
		if (lastConfig.equals(config)) return;
		lastConfig = config;
		lines.clear();
		try {
			JSONArray raw = new JSONArray(config.isEmpty() ? "[]" : config);
			for (int i = 0; i < raw.length(); i++) lines.add(raw.getJSONObject(i));
		} catch (JSONException bad) { /* invalid file is shown by the core error */ }
	}

	private static BypassRule from(JSONObject r) {
		return new BypassRule(r.optBoolean("enabled"), r.optString("name"), r.optString("destination"),
					r.optString("interface"), r.optString("localNetwork"), r.optString("protocol"),
					r.optString("ports"), r.optString("when"));
	}
	private static JSONObject object(BypassRule r) {
		try {
			return new JSONObject().put("name", r.name).put("enabled", r.enabled)
					.put("destination", r.destination).put("interface", r.device).put("localNetwork", r.subnet)
					.put("protocol", r.protocol).put("ports", r.ports).put("when", r.when);
		} catch (JSONException e) { throw new IllegalStateException(e); }
	}
	private String changed(int index, BypassRule rule) {
		JSONArray next = new JSONArray();
		for (int i = 0; i < lines.size(); i++) {
			if (i == index) { if (rule != null) next.put(object(rule)); }
			else next.put(lines.get(i));
		}
		if (index < 0 && rule != null) next.put(object(rule));
		return next.toString();
	}

	private void edit(int index) {
		if (saving || loading || !canEdit() || (index < 0 && lines.size() >= MAX_RULES)) return;
		final JSONObject expected = lastState;
		loading = true; setBusy(true);
		new Thread(() -> {
			try {
				JSONObject snapshot = Api.bypassInterfaces();
				activity.runOnUiThread(() -> {
					loading = false;
					if (activity.isFinishing() || activity.isDestroyed()) return;
					setBusy(false);
					if (!expected.optString("session").equals(snapshot.optString("session"))
							|| !expected.optString("revision").equals(snapshot.optString("revision"))) {
						render(snapshot); loadAgain(); return;
					}
					BypassActivity.open(activity, index, snapshot);
				});
			} catch (Exception e) {
				activity.runOnUiThread(() -> {
					loading = false;
					if (activity.isFinishing() || activity.isDestroyed()) return;
					setBusy(false); loadAgain();
					Sheet.info(activity, getString(R.string.bypass_failed), errorText(e));
				});
			}
		}, "bypass-interfaces").start();
	}

	private void save(String next) {
		if (saving || loading || !canEdit()) {
			if (!editing) {
				renderedState = null;
				render(lastState);
			}
			return;
		}
		saving = true;
		setBusy(true);
		final String expected = lastState.optString("config");
		final String scope = lastState.optString("scope");
		final String session = lastState.optString("session");
		new Thread(() -> {
			try {
				JSONObject result = Api.saveBypass(next, expected, scope, session);
				activity.runOnUiThread(() -> {
					if (activity.isFinishing() || activity.isDestroyed()) return;
					saving = false;
					if (editing) { android.widget.Toast.makeText(activity, R.string.bypass_saved, android.widget.Toast.LENGTH_SHORT).show(); activity.finish(); return; }
					setBusy(false);
					render(result);
					loadAgain();
				});
			} catch (Exception e) {
				activity.runOnUiThread(() -> {
					if (activity.isFinishing() || activity.isDestroyed()) return;
					saving = false;
					if (editing && String.valueOf(e.getMessage()).contains("bypass profile changed")) {
						android.widget.Toast.makeText(activity, R.string.bypass_profile_changed, android.widget.Toast.LENGTH_LONG).show();
						activity.finish(); return;
					}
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
		String message = String.valueOf(e.getMessage());
		if (message.contains("overlaps rule ")) return getString(R.string.bypass_conflict, message.substring(message.lastIndexOf(' ') + 1));
		if (message.contains("maximum ")) return getString(R.string.bypass_limit);
		if (message.contains("bypass profile changed")) return getString(R.string.bypass_profile_changed);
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
		String signature = state.optString("session") + ":" + state.optLong("generation") + ":" + state.optBoolean("readOnly") + state.optString("scope") + "\u0000" + state.optString("config") + "\u0000" + error + "\u0000"
				+ state.optInt("active") + ":" + state.optInt("total");
		// Retain existing rows when only switch state changes; parse each rule once.
		int active = 0, off = 0;
		boolean same = !lines.isEmpty() && warningLabel != null && ruleRows.size() == lines.size();
		List<BypassRule> parsed = new ArrayList<>(lines.size());
		for (int i = 0; i < lines.size(); i++) {
			BypassRule rule = from(lines.get(i));
			parsed.add(rule);
			if (!rule.enabled) off++;
			else if ("active".equals(stateCode(i))) active++;
			if (same && !ruleRows.get(i).rule.sameDefinition(rule)) same = false;
		}
		String count = error.isEmpty() && !lines.isEmpty() ? getString(R.string.bypass_status, active, lines.size() - active - off, off) : "";
		MainActivity.setText(statusLabel, count);
		String warning = state.optBoolean("readOnly") && !state.optString("scope").isEmpty() ? getString(R.string.bypass_read_only) : !canEdit() ? getString(R.string.bypass_profile_needed) : error;
		if (same) {
			updateWarning(warning);
			for (int i = 0; i < parsed.size(); i++) ruleRows.get(i).update(parsed.get(i), i);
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
			else showListMessage(R.string.bypass_empty_title, !canEdit() ? warning : getString(R.string.bypass_empty), false);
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

		TextView address = Ui.label(activity, r.name.isEmpty() ? r.destination : r.name, 16f, Theme.text);
		address.setTypeface(null, android.graphics.Typeface.BOLD);
		address.setSingleLine();
		address.setEllipsize(android.text.TextUtils.TruncateAt.END);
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
			if (saving || loading || !canEdit() || !rule.validFields()) {
				sw.setChecked(rule.enabled);
				return;
			}
			save(changed(index, rule.enabled(on)));
		});
		top.addView(sw);
		card.addView(top);

		if (valid) {
			String text = (r.name.isEmpty() ? "" : r.destination + " · ") + protocolLabel(r.protocol)
					+ ("*".equals(r.ports) ? "" : " " + r.ports.replace(",", ", "));
			if (!r.subnet.isEmpty()) text += " · " + r.subnet;
			text += " · " + activationLabel(r.when);
			card.addView(Ui.label(activity, text, 13f, Theme.text2));
		}

		card.addView(ruleStatus);
		bound.update(r, index);
		card.setFocusable(true);
		card.setOnClickListener(v -> edit(index));

		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
		if (index == 0) lp.topMargin = dp(8);
		rows.addView(card, lp);
	}

	private String stateCode(int index) {
		return states == null ? "unknown" : states.optString(index, "unknown");
	}

	private String stateText(String code) {
		switch (code) {
			case "active": return getString(R.string.bypass_active);
			case "off": return getString(R.string.bypass_off);
			case "network": return getString(R.string.bypass_network);
			case "interface": return getString(R.string.bypass_interface);
			case "route": return getString(R.string.bypass_route);
			case "ambiguous": return getString(R.string.bypass_ambiguous);
			case "stopped": return getString(R.string.bypass_stopped);
			case "exit": return getString(R.string.bypass_wait_exit);
			case "managed": return getString(R.string.bypass_managed);
			case "protected": return getString(R.string.bypass_protected);
			case "error": return getString(R.string.bypass_failed);
			case "invalid": return getString(R.string.bypass_rule_invalid);
			default: return getString(R.string.bypass_unknown);
		}
	}
	private String protocolLabel(String protocol) {
		if ("all".equals(protocol)) return getString(R.string.bypass_all);
		if ("icmp".equals(protocol)) return "ICMP / ICMPv6";
		return "both".equals(protocol) ? "TCP + UDP" : protocol.toUpperCase(java.util.Locale.ROOT);
	}
	private String deviceLabel(String key) {
		if ("system".equals(key)) return getString(R.string.bypass_system);
		return key.startsWith("wlan") ? "Wi-Fi · " + key : key;
	}

	void back() {
		if (saving) return;
		if (dirty != null && dirty.getAsBoolean())
			Sheet.confirm(activity, getString(R.string.bypass_discard), "", getString(R.string.bypass_leave), activity::finish);
		else activity.finish();
	}

	private LinearLayout editorSection(LinearLayout form) {
		LinearLayout section = col();
		section.setPadding(dp(14), dp(12), dp(14), dp(14));
		section.setBackground(Ui.rounded(activity, Theme.surfaceContainer, 20));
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

	private TextView choice(LinearLayout parent, String label, Runnable click) {
		TextView button = Ui.tonal(activity, label);
		button.setOnClickListener(v -> click.run());
		parent.addView(button, new LinearLayout.LayoutParams(-1, dp(48)));
		return button;
	}

	private String activationLabel(String when) {
		return getString("exit".equals(when) ? R.string.bypass_when_exit : R.string.bypass_when_core);
	}

	private void editor(int index) {
		BypassRule r = index >= 0 ? from(lines.get(index)) : BypassRule.create();
		if (index >= 0) rows.addView(Ui.label(activity, stateText(stateCode(index)), 13f, Theme.text2));
		LinearLayout basic = editorSection(rows);
		EditText name = field(basic, R.string.bypass_name, "", r.name);
		EditText dst = field(basic, R.string.bypass_dest, "192.168.1.0/24 / 2001:db8::/64", r.destination);
		EditText device = field(basic, R.string.bypass_device, "system / wlan0 / tun0", r.device);
		List<String> keys = new ArrayList<>(), labels = new ArrayList<>();
		keys.add("system"); labels.add(getString(R.string.bypass_system));
		for (int i = 0; links != null && i < links.length(); i++) {
			JSONObject link = links.optJSONObject(i);
			if (link == null) continue;
			String key = link.optString("name");
			if (key.isEmpty() || keys.contains(key)) continue;
			keys.add(key); labels.add(deviceLabel(key) + " · " + link.optString("address"));
		}
		choice(basic, getString(R.string.bypass_select_interface), () ->
				Sheet.choice(activity, getString(R.string.bypass_device), labels.toArray(new String[0]),
						keys.indexOf(device.getText().toString()), i -> device.setText(keys.get(i))));
		EditText scope = field(basic, R.string.bypass_scope, "192.168.1.0/24 / fd00::/64", r.subnet);

		LinearLayout traffic = editorSection(rows);
		String[] protocols = {"all", "tcp", "udp", "both", "icmp"};
		String[] protocol = {r.protocol};
		String[] protocolLabels = {protocolLabel("all"), "TCP", "UDP", "TCP + UDP", "ICMP / ICMPv6"};
		traffic.addView(Ui.label(activity, getString(R.string.bypass_editor_protocol), 13f, Theme.text2));
		TextView protocolChoice = Ui.tonal(activity, protocolLabel(protocol[0]));
		traffic.addView(protocolChoice, new LinearLayout.LayoutParams(-1, dp(48)));
		protocolChoice.setOnClickListener(v -> Sheet.choice(activity, getString(R.string.bypass_editor_protocol),
				protocolLabels, Arrays.asList(protocols).indexOf(protocol[0]), i -> {
					protocol[0] = protocols[i];
					protocolChoice.setText(protocolLabels[i]);
				}));
		EditText ports = field(traffic, R.string.bypass_ports, "* / 80,443,8000-8100", r.ports);
		String[] when = {r.when};
		traffic.addView(Ui.label(activity, getString(R.string.bypass_activation), 13f, Theme.text2));
		TextView activation = Ui.tonal(activity, activationLabel(when[0]));
		traffic.addView(activation, new LinearLayout.LayoutParams(-1, dp(48)));
		activation.setOnClickListener(v -> Sheet.choice(activity, getString(R.string.bypass_activation),
				new String[]{activationLabel("core"), activationLabel("exit")}, "exit".equals(when[0]) ? 1 : 0,
				i -> { when[0] = i == 0 ? "core" : "exit"; activation.setText(activationLabel(when[0])); }));

		dirty = () -> !name.getText().toString().equals(r.name) || !dst.getText().toString().equals(r.destination)
				|| !device.getText().toString().equals(r.device) || !scope.getText().toString().equals(r.subnet)
				|| !protocol[0].equals(r.protocol) || !ports.getText().toString().equals(r.ports) || !when[0].equals(r.when);
		if (index >= 0) {
			choice(rows, getString(R.string.bypass_delete_rule), () -> Sheet.confirm(activity,
					getString(R.string.bypass_confirm), r.name.isEmpty() ? r.destination : r.name,
					getString(R.string.bypass_delete), () -> save(changed(index, null)))).setTextColor(Theme.error);
		}
		action.setOnClickListener(v -> {
			if (saving) return;
			BypassRule candidate = new BypassRule(r.enabled, name.getText().toString(), dst.getText().toString(),
					device.getText().toString(), scope.getText().toString(), protocol[0], ports.getText().toString(), when[0]);
			switch (candidate.invalidField()) {
				case NAME: showFieldError(name, R.string.bypass_bad_name); return;
				case DESTINATION: showFieldError(dst, R.string.bypass_bad_destination); return;
				case DEVICE: showFieldError(device, R.string.bypass_bad_device); return;
				case SCOPE: showFieldError(scope, R.string.bypass_bad_scope); return;
				case PORTS: showFieldError(ports, R.string.bypass_bad_ports); return;
				case NONE: break;
				default: toast(getString(R.string.bypass_invalid)); return;
			}
			save(changed(index, candidate));
		});
	}
}
