// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle
package com.aisyle.tailnova;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

final class SettingsPage {
	private final MainActivity host;

	SettingsPage(MainActivity host) {
		this.host = host;
	}

	void build(JSONObject st) {
		host.pSettings.removeAllViews();
		LinearLayout c2 = host.group(host.pSettings, host.getString(R.string.services));
		host.addToggle(MainActivity.TAB_SETTINGS, c2, R.drawable.ic_terminal, "run-ssh", host.getString(R.string.t_ssh),
				host.getString(R.string.t_ssh_sub), st, "ssh");
		addWirelessAdb(c2, st);

		buildTaildropSettings(st);
		buildTaildriveSettings();

		// Appearance sits last on purpose: it is the group someone goes
		// looking for once, not the one they came to this tab for.
		LinearLayout ap = host.group(host.pSettings, host.getString(R.string.appearance));
		host.action(ap, R.drawable.ic_palette, host.getString(R.string.theme_mode),
				themeLabels()[selectedTheme()], v -> chooseTheme());
		host.action(ap, R.drawable.ic_globe, host.getString(R.string.app_language),
				languageLabels()[AppLanguage.selected(host)], v -> chooseLanguage());
		boolean dark = Theme.darkNow(host);
		Ui.Toggle black = host.addSwitch(ap, R.drawable.ic_moon, host.getString(R.string.amoled),
				dark ? host.getString(R.string.amoled_sub) : host.getString(R.string.amoled_needs_dark),
				dark && Theme.amoled(host), on -> {
					Theme.applyAmoled(host, on);
					host.styleChrome();
				});
		host.setRowEnabled(black, dark, dark);
		TextView offline = host.note(host.pSettings, host.getString(R.string.daemon_stopped_note));
		host.bind(MainActivity.TAB_SETTINGS, st, snapshot -> offline.setVisibility(MainActivity.daemonUp(snapshot) ? View.GONE : View.VISIBLE));
	}

	private String[] languageLabels() {
		return new String[] { host.getString(R.string.app_language_system),
				host.getString(R.string.app_language_chinese), host.getString(R.string.app_language_english) };
	}

	private void chooseLanguage() {
		Sheet.choice(host, host.getString(R.string.app_language), languageLabels(),
				AppLanguage.selected(host), choice -> {
					if (!host.isFinishing() && !host.isDestroyed()) {
						AppLanguage.select(host, choice);
					}
				});
	}

	private static final int[] THEME_MODES = { Theme.MODE_SYSTEM, Theme.MODE_LIGHT, Theme.MODE_DARK };

	private String[] themeLabels() {
		return new String[] { host.getString(R.string.theme_system),
				host.getString(R.string.theme_light), host.getString(R.string.theme_dark) };
	}

	private int selectedTheme() {
		int mode = Theme.mode(host);
		for (int i = 0; i < THEME_MODES.length; i++) {
			if (THEME_MODES[i] == mode) return i;
		}
		return 0;
	}

	private void chooseTheme() {
		Sheet.choice(host, host.getString(R.string.theme_mode), themeLabels(),
				selectedTheme(), choice -> {
					if (!host.isFinishing() && !host.isDestroyed() && Theme.mode(host) != THEME_MODES[choice]) {
						Theme.setMode(host, THEME_MODES[choice]);
						host.recreate();
					}
				});
	}

	private void buildTaildropSettings(JSONObject st) {
		// Taildrop gets its own group: the receive folder is a real setting,
		// not a footnote under software updates. Everything here is about
		// where arriving files go and how to get to them.
		LinearLayout td = host.group(host.pSettings, host.getString(R.string.taildrop_group));
		View folder = host.action(td, R.drawable.ic_folder, host.getString(R.string.receive_folder),
				host.getString(R.string.receive_folder_sub, Store.receiveLabel(host)), v -> host.showReceiveFolderSheet());
		host.bind(MainActivity.TAB_SETTINGS, st, snapshot -> MainActivity.setSubtitle(folder,
				host.getString(R.string.receive_folder_sub, Store.receiveLabel(host))));
		host.action(td, R.drawable.ic_send, host.getString(R.string.receive_open),
				host.getString(R.string.taildrop_folder_sub),
				v -> host.openTaildropFolder());
		View viewer = host.action(td, R.drawable.ic_list, host.getString(R.string.folder_open_with),
				ReceiveFolderOpener.label(host), v -> chooseFolderViewer());
		host.bind(MainActivity.TAB_SETTINGS, st, snapshot -> MainActivity.setSubtitle(viewer, ReceiveFolderOpener.label(host)));
	}

	private void buildTaildriveSettings() {
		LinearLayout drive = host.group(host.pSettings, host.getString(R.string.taildrive_group));
		// Quad100's WebDAV endpoint is provided by the Tailscale daemon itself.
		// A file manager talks to it directly; the APK never accesses the files.
		MainActivity.setCopyValue(host.copyRow(drive, R.drawable.ic_folder, R.string.drive_copy_link),
				"http://100.100.100.100:8080/");
		host.note(host.pSettings, host.getString(R.string.drive_material_files));
	}

	private void chooseFolderViewer() {
		Map<String, String> apps = ReceiveFolderOpener.choices(host);
		List<String> keys = new ArrayList<>(apps.keySet());
		int checked = keys.indexOf(Store.folderViewer(host));
		Sheet.choice(host, host.getString(R.string.folder_open_with), apps.values().toArray(new String[0]), checked, choice -> {
			if (host.isFinishing() || host.isDestroyed()) return;
			Store.setFolderViewer(host, keys.get(choice));
			host.rebuildSettings();
		});
	}

	private void addWirelessAdb(LinearLayout services, JSONObject st) {
		Ui.Toggle sw = host.addSwitch(services, R.drawable.ic_wifi, host.getString(R.string.wireless_adb_switch),
				"", Api.adbWirelessOn(st), host::setWirelessAdb);
		host.bind(MainActivity.TAB_SETTINGS, st, snapshot -> {
			boolean on = Api.adbWirelessOn(snapshot);
			boolean shown = host.controlMutation.shown("adb", on);
			String ip = host.tsAddress(snapshot, false);
			String address = on && !ip.isEmpty() ? ip + ":" + snapshot.optString("adbPort").trim() : "";
			sw.setChecked(shown);
			MainActivity.setSubtitle((View) sw.getParent(), address);
			host.setRowEnabled(sw, !host.controlMutation.active(), true);
		});
	}
}
