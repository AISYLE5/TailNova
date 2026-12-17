// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONObject;
import java.util.List;

/** List and editor use separate entries on Android's back stack. */
public final class BypassActivity extends Activity {
	private static final String INDEX = "index";
	private static final String SNAPSHOT = "snapshot";
	private final Activity activity = this;
	private LinearLayout rows;
	private TextView action;
	private String wifi;
	private List<String> lines;
	private boolean saving, paused, editing, supportsSwitches;
	private JSONObject lastState;
	private int request;

	@Override protected void onCreate(Bundle saved) {
		super.onCreate(saved);
		Theme.apply(this);
		editing = getIntent().hasExtra(INDEX);
		int index = getIntent().getIntExtra(INDEX, -1);
		setTitle(!editing ? R.string.bypass_title
				: index < 0 ? R.string.bypass_add : R.string.bypass_edit_title);
		LinearLayout page = col();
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
		if (!editing) {
			ImageView refresh = icon(R.drawable.ic_refresh, R.string.refresh);
			refresh.setOnClickListener(v -> load());
			bar.addView(refresh);
		}
		page.addView(bar);
		ScrollView scroll = new ScrollView(this);
		scroll.setClipToPadding(false);
		scroll.setPadding(dp(20), dp(12), dp(20), dp(20));
		rows = col();
		scroll.addView(rows);
		page.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
		action = Ui.button(this, getString(editing ? R.string.bypass_save : R.string.bypass_add), true);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, dp(54));
		lp.setMargins(dp(20), dp(12), dp(20), dp(16));
		page.addView(action, lp);
		setContentView(page);
		if (editing) {
			try {
				bind(new JSONObject(getIntent().getStringExtra(SNAPSHOT)));
			} catch (org.json.JSONException e) {
				finish();
				return;
			}
			if (index < -1 || index >= lines.size()) { finish(); return; }
			editor(index);
		} else {
			action.setOnClickListener(v -> edit(-1));
			setBusy(true);
			rows.addView(Ui.label(this, getString(R.string.loading), 15f, Theme.text2));
		}
	}

	@Override protected void onResume() {
		super.onResume();
		if (!editing) load();
	}

	private void setBusy(boolean busy) {
		action.setEnabled(!busy);
		action.setAlpha(busy ? 0.45f : 1f);
	}

	private void load() {
		if (saving) return;
		int token = ++request;
		setBusy(true);
		new Thread(() -> {
			try {
				JSONObject state = Api.bypass(null);
				runOnUiThread(() -> {
					if (isFinishing() || isDestroyed() || token != request) return;
					render(state);
					setBusy(false);
				});
			} catch (Exception e) {
				runOnUiThread(() -> {
					if (isFinishing() || isDestroyed() || token != request) return;
					rows.removeAllViews();
					rows.addView(Ui.label(this, errorText(e), 15f, Theme.text2));
					TextView retry = Ui.tonal(this, getString(R.string.retry));
					retry.setOnClickListener(v -> load());
					rows.addView(retry);
				});
			}
		}, "bypass-read").start();
	}

	private void bind(JSONObject state) {
		lastState = state;
		wifi = state.optString("wifi");
		supportsSwitches = state.optBoolean("switches");
		String config = state.optString("config");
		lines = BypassRule.lines(config);
		paused = BypassRule.paused(config);
	}

	private void edit(int index) {
		if (saving || !action.isEnabled()) return;
		startActivity(new Intent(this, BypassActivity.class).putExtra(INDEX, index)
				.putExtra(SNAPSHOT, lastState.toString()));
	}

	private void save(String next) {
		if (saving || !action.isEnabled()) {
			if (!editing) render(lastState);
			return;
		}
		saving = true;
		setBusy(true);
		new Thread(() -> {
			try {
				if (!Api.bypass(null).optString("config").equals(lastState.optString("config")))
					throw new IllegalStateException(getString(R.string.bypass_changed));
				JSONObject result = Api.bypass(next);
				runOnUiThread(() -> {
					if (isFinishing() || isDestroyed()) return;
					saving = false;
					if (editing) { finish(); return; }
					setBusy(false);
					render(result);
				});
			} catch (Exception e) {
				runOnUiThread(() -> {
					if (isFinishing() || isDestroyed()) return;
					saving = false;
					setBusy(false);
					if (!editing) load();
					Sheet.info(this, getString(R.string.bypass_failed), errorText(e));
				});
			}
		}, "bypass-save").start();
	}

	private int dp(int value) { return Ui.dp(this, value); }
	private void toast(String message) { Snack.show(this, message); }
	private String errorText(Exception e) {
		if (e instanceof Root.Denied) return getString(R.string.err_root);
		return e.getMessage() == null ? getString(R.string.unknown_error) : e.getMessage();
	}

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

	private LinearLayout col() {
		LinearLayout view = new LinearLayout(this);
		view.setOrientation(LinearLayout.VERTICAL);
		return view;
	}

	private Ui.Toggle addSwitch(LinearLayout parent, int icon, String title, String sub, boolean checked) {
		LinearLayout row = new LinearLayout(this);
		row.setGravity(Gravity.CENTER_VERTICAL);
		row.setPadding(dp(16), dp(14), dp(12), dp(14));
		if (icon != 0) row.addView(Ui.iconTile(this, icon, Theme.primaryContainer, Theme.onPrimaryContainer, 40));
		LinearLayout labels = col();
		labels.setPadding(icon == 0 ? 0 : dp(12), 0, dp(6), 0);
		TextView t = Ui.label(this, title, 16f, Theme.text);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		labels.addView(t);
		if (sub != null) {
			TextView s = Ui.label(this, sub, 13f, Theme.text2);
			s.setPadding(0, dp(4), 0, 0);
			labels.addView(s);
		}
		row.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
		Ui.Toggle toggle = Ui.toggle(this, checked);
		toggle.setContentDescription(title);
		row.addView(toggle);
		row.setBackground(Ui.press(this, 22));
		row.setOnClickListener(v -> { if (toggle.isEnabled()) toggle.performClick(); });
		parent.addView(row);
		return toggle;
	}

	private String bypassStatus(JSONObject state) {
		if (state.has("error")) return state.optString("error");
		if (BypassRule.paused(state.optString("config"))) return getString(R.string.bypass_pause_hint);
		int total = state.optInt("total");
		return total == 0 ? getString(R.string.bypass_off)
				: getString(R.string.bypass_status, state.optInt("active"), total);
	}

	private void render(JSONObject state) {
		bind(state);
		rows.removeAllViews();
		if (lines.isEmpty()) {
			LinearLayout empty = col();
			empty.setGravity(Gravity.CENTER);
			empty.setPadding(dp(16), dp(24), dp(16), dp(24));
			empty.setBackground(Ui.rounded(activity, Theme.surfaceContainerLow, 22));
			empty.addView(Ui.iconTile(activity, R.drawable.ic_route,
					Theme.primaryContainer, Theme.onPrimaryContainer, 52));
			TextView hint = Ui.label(activity, getString(R.string.bypass_empty), 14f, Theme.text2);
			hint.setGravity(Gravity.CENTER);
			hint.setLineSpacing(dp(4), 1);
			hint.setPadding(0, dp(14), 0, 0);
			empty.addView(hint);
			rows.addView(empty);
			return;
		}
		LinearLayout master = col();
		master.setBackground(Ui.rounded(activity, Theme.surfaceContainerHigh, 22));
		Ui.Toggle all = addSwitch(master, R.drawable.ic_route, getString(R.string.bypass_master),
				bypassStatus(state), !paused);
		all.setContentDescription(getString(R.string.bypass_master));
		all.setOnCheckedChangeListener(on -> {
			if (saving || !supportsSwitches) {
				all.setChecked(!paused);
				if (!supportsSwitches) toast(getString(R.string.bypass_update));
				return;
			}
			save(BypassRule.config(String.join("\n", lines), !on));
		});
		rows.addView(master);
		TextView caption = Ui.label(activity, getString(R.string.bypass_count, lines.size()), 13f, Theme.text2);
		caption.setPadding(dp(4), dp(18), 0, dp(2));
		rows.addView(caption);
		for (int i = 0; i < lines.size(); i++) addRuleCard(i, BypassRule.from(lines.get(i)));
	}

	private void addRuleCard(int index, BypassRule r) {
		LinearLayout card = col();
		card.setPadding(dp(16), dp(10), dp(12), dp(14));
		card.setBackground(Ui.ripple(activity, Ui.rounded(activity, Theme.surfaceContainer, 20),
				Theme.withAlpha(Theme.primary, 0x20), null));
		LinearLayout top = new LinearLayout(activity);
		top.setGravity(Gravity.CENTER_VERTICAL);
		TextView address = Ui.label(activity, r.destination, 17f, Theme.text);
		address.setTypeface(null, android.graphics.Typeface.BOLD);
		top.addView(address, new LinearLayout.LayoutParams(0, -2, 1));
		Ui.Toggle sw = Ui.toggle(activity, r.enabled);
		sw.setContentDescription(getString(R.string.bypass_enabled) + " " + r.destination);
		sw.setOnCheckedChangeListener(on -> {
			if (saving || !supportsSwitches || !r.validFields()) {
				sw.setChecked(r.enabled);
				if (!saving) toast(getString(!supportsSwitches ? R.string.bypass_update : R.string.bypass_invalid));
				return;
			}
			save(BypassRule.config(BypassRule.changed(lines, index, r.enabled(on)), paused));
		});
		top.addView(sw);
		card.addView(top);
		LinearLayout path = new LinearLayout(activity);
		path.setGravity(Gravity.CENTER_VERTICAL);
		boolean selected = r.enabled && !paused;
		TextView proto = Ui.label(activity, r.protocol.toUpperCase(java.util.Locale.ROOT), 12f,
				selected ? Theme.onPrimaryContainer : Theme.text2);
		proto.setTypeface(null, android.graphics.Typeface.BOLD);
		proto.setBackground(Ui.rounded(activity, selected ? Theme.primaryContainer : Theme.surfaceContainerHighest, 8));
		proto.setPadding(dp(8), dp(4), dp(8), dp(4));
		path.addView(proto);
		TextView route = Ui.label(activity, r.ports.replace(",", ", ") + "  →  " + r.device, 14f, Theme.text);
		route.setPadding(dp(10), 0, 0, 0);
		path.addView(route, new LinearLayout.LayoutParams(0, -2, 1));
		card.addView(path);
		LinearLayout bottom = new LinearLayout(activity);
		bottom.setGravity(Gravity.CENTER_VERTICAL);
		bottom.setPadding(0, dp(10), 0, 0);
		String status = getString(!r.enabled ? R.string.bypass_disabled
				: paused ? R.string.bypass_paused : R.string.bypass_on);
		if (!r.subnet.isEmpty()) status += "  ·  " + r.subnet;
		bottom.addView(Ui.label(activity, status, 13f, Theme.text2), new LinearLayout.LayoutParams(0, -2, 1));
		bottom.addView(Ui.label(activity, getString(R.string.bypass_edit) + "  ›", 14f, Theme.primary));
		card.addView(bottom);
		card.setOnClickListener(v -> { if (!saving) edit(index); });
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
		lp.topMargin = dp(10);
		rows.addView(card, lp);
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

	private EditText field(LinearLayout form, int label, String hint, String value) {
		TextView title = Ui.label(activity, getString(label), 13f, Theme.text2);
		title.setPadding(0, dp(10), 0, dp(5));
		form.addView(title);
		EditText input = new EditText(this);
		input.setSingleLine(true);
		input.setHint(hint);
		input.setContentDescription(getString(label));
		input.setTextColor(Theme.text);
		input.setHintTextColor(Theme.hint);
		input.setTextSize(15f);
		input.setPadding(dp(14), 0, dp(14), 0);
		input.setBackground(Ui.fieldBg(this));
		input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
				| android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
		input.setText(value);
		form.addView(input, new LinearLayout.LayoutParams(-1, dp(48)));
		return input;
	}

	private void editor(int index) {
		BypassRule r = index < 0 ? new BypassRule("", "", "", "tcp", "")
				: BypassRule.from(lines.get(index));
		LinearLayout form = rows;
		LinearLayout header = col();
		header.setBackground(Ui.rounded(activity, Theme.surfaceContainer, 20));
		Ui.Toggle enabled = addSwitch(header, 0, getString(R.string.bypass_enabled),
				paused ? getString(R.string.bypass_pause_hint) : null, r.enabled);
		enabled.setContentDescription(getString(R.string.bypass_enabled));
		if (!supportsSwitches) {
			enabled.setEnabled(false);
			header.getChildAt(0).setOnClickListener(v -> toast(getString(R.string.bypass_update)));
		}
		form.addView(header);
		EditText dst = field(form, R.string.bypass_dest, "192.168.1.0/24", r.destination);
		EditText dev = field(form, R.string.bypass_device, "wlan0 / tun0", r.device);
		EditText scope = field(form, R.string.bypass_scope, wifi.isEmpty()
				? "192.168.1.0/24" : getString(R.string.bypass_current, wifi), r.subnet);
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
		form.addView(Ui.spacer(activity, 16));
		form.addView(protocols);
		EditText ports = field(form, R.string.bypass_ports, "80,443", r.ports);
		if (index >= 0) {
			TextView remove = Ui.label(activity, getString(R.string.bypass_delete_rule), 14f, Theme.error);
			remove.setGravity(Gravity.CENTER);
			remove.setBackground(Ui.press(activity, 16));
			remove.setOnClickListener(v -> {
				if (saving) return;
				String current = lines.get(index);
				Sheet.confirm(activity, getString(R.string.bypass_confirm), current,
						getString(R.string.bypass_delete), true, () -> {
							if (!isFinishing() && !isDestroyed() && !saving && index < lines.size()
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
					scope.getText().toString(), protocol, ports.getText().toString(), enabled.isChecked());
			if (!candidate.validFields()) {
				toast(getString(R.string.bypass_invalid));
				return;
			}
			save(BypassRule.config(BypassRule.changed(lines, index, candidate), paused));
		});
	}
}
