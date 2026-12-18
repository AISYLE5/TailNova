// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.paras.tailbridge;

import android.app.Activity;
import android.content.Intent;
import android.content.res.Configuration;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkRequest;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Tailscale for a rooted phone running the daemon in userspace mode.
 *
 * Deliberately small: every control here was verified to actually change
 * something on the device. Taildrop is the headline feature; the rest is
 * status, device list, the preference toggles that genuinely take effect,
 * service control, software updates and the daemon log.
 *
 * There is no web interface: this app is the whole thing.
 */
public class MainActivity extends Activity {

	private static final String TAG = "TailBridge";

	private static final String CONSOLE_URL = "https://login.tailscale.com/admin/machines";
	private static final String DNS_CONSOLE_URL = "https://login.tailscale.com/admin/dns";
	private static final int TAB_SEND = 0;
	private static final int TAB_BYPASS = 1;
	private static final int TAB_SETTINGS = 2;
	private static final int TAB_SYSTEM = 3;
	private static final int TAB_COUNT = 4;
	private static final String STATE_TAB = "mainTab";
	private static final String[] TAB_KEYS = { "send", "bypass", "settings", "system" };
	private static final String GITHUB_URL = "https://github.com/AISYLE5/tailscaled-reborn";
	private static final int REQ_PICK = 1001;
	/** SAF tree picker for the Taildrop receive folder. */
	private static final int REQ_TREE = 1002;

	private final Handler ui = new Handler(Looper.getMainLooper());

	/** The supervisor's state line in the daemon group, updated on every poll. */
	private TextView supervisorSub;

	/** Wakes the peer list when wifi or mobile data flips, so a toggle reflects
	 *  online/offline without restarting the app. */
	private ConnectivityManager.NetworkCallback networkCallback;

	/** Stable node ID -> peer. Host names may be duplicated. */
	private final Map<String, Api.Peer> peers = new LinkedHashMap<>();
	/** The same peers, parsed once per status document. */
	private List<Api.Peer> peerList = new ArrayList<>();
	/** The subset that is currently reachable. Sending is allowed to these only. */
	private final Set<String> onlinePeers = new LinkedHashSet<>();
	/** peers ticked as send targets. */
	private final Set<String> chosen = new LinkedHashSet<>();
	/** pref key -> the switch showing it, so a failed write can be undone. */
	private final Map<String, Ui.Toggle> switches = new LinkedHashMap<>();

	private TextView statusView;
	private View dotView;

	private LinearLayout pSend;
	private LinearLayout pBypass;
	private BypassScreen bypassScreen;
	private LinearLayout pSettings;
	private LinearLayout pSystem;
	private final View[] navs = new View[TAB_COUNT];
	private int currentTab = TAB_SEND;

	private TextView sendBtn;
	/** row that offers the software update once a newer build is known. */
	private View updateRow;
	private TextView updateTitle;
	private TextView updateSub;

	private JSONObject status;
	private boolean polling;
	private static final long POLL_MS = 15000;
	/** A refresh is already running. A second one would only race it. */
	private boolean refreshing;
	private boolean statusRecovery;
	/** Something asked for a refresh while one was running. */
	private boolean refreshAgain;
	/** Which tab bodies are stale. Only the visible one is rebuilt. */
	private final boolean[] dirty = new boolean[TAB_COUNT];
	/** Invalidates the tail of a tab animation when another tab is chosen. */
	private int tabEpoch;
	private volatile String latestVersion = "";
	/** Whether adbd is listening for TCP connections. */
	private volatile boolean adbWireless;

	private final List<Uri> pendingUris = new ArrayList<>();
	/** Started from a share sheet rather than the launcher. */
	private boolean shareLaunch;
	/** The share-sheet device picker has already been offered this launch. */
	private boolean pickerShown;
	/** Destinations of the in-flight picker, handed straight to dispatch. */
	private final List<String> lastPick = new ArrayList<>();
	private String defaultTargets = "";

	private ImageView pullSpinner;
	private int receivedCount;

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		// Resolve Material You before the layout is inflated: the theme
		// resource has to be in place before the first view exists.
		Theme.apply(this);
		setContentView(R.layout.activity_main);

		statusView = findViewById(R.id.status);
		dotView = findViewById(R.id.dot);
		pSend = findViewById(R.id.pSend);
		pBypass = findViewById(R.id.pBypass);
		pSettings = findViewById(R.id.pSettings);
		pSystem = findViewById(R.id.pSystem);
		styleChrome();

		navs[TAB_SEND] = findViewById(R.id.navSend);
		navs[TAB_BYPASS] = findViewById(R.id.navBypass);
		navs[TAB_SETTINGS] = findViewById(R.id.navSettings);
		navs[TAB_SYSTEM] = findViewById(R.id.navSystem);
		for (int i = 0; i < navs.length; i++) {
			final int n = i;
			navs[i].setOnClickListener(v -> tab(n));
		}

		FloatingNavHost bar = findViewById(R.id.navBar);
		bar.setListener(new FloatingNavHost.Listener() {
			@Override public void preview(int index) { styleTabs(tabAvailable(index) ? index : currentTab); }
			@Override public void select(int index) { tab(index); }
		});
		applyWindowInsets();

		pullSpinner = findViewById(R.id.pullSpinner);

		defaultTargets = getPreferences(0).getString("targetNodeIds", "");
		android.content.Intent launch = getIntent();
		if (launch != null && launch.getAction() != null
				&& (android.content.Intent.ACTION_SEND.equals(launch.getAction())
					|| android.content.Intent.ACTION_SEND_MULTIPLE.equals(launch.getAction()))) {
			shareLaunch = true;
		}
		// A recreated activity (process death, not rotation: the manifest
		// handles those) already restores its staged files in
		// onRestoreInstanceState. Capturing the launch intent again would
		// append the same share a second time.
		if (savedInstanceState == null) {
			captureShare(launch);
		}
		tab(restoreTab(savedInstanceState));
		askNotificationPermission();
		registerNetworkWatcher();
		cleanCache();
	}

	/**
	 * Drop staged copies from previous runs.
	 *
	 * <p>Every send copies the picked files into the app cache before the
	 * daemon reads them. Nothing deleted them afterwards, so a few large
	 * transfers quietly filled the cache and Android eventually cleared it
	 * at a bad moment. A send cleans up after itself; this catches the one
	 * that was interrupted.
	 */
	private void cleanCache() {
		new Thread(() -> {
			// Anything staged in the last minute may belong to the share
			// intent that launched this activity, so leave it alone.
			long before = System.currentTimeMillis() - 60_000L;
			java.io.File send = new java.io.File(getCacheDir(), "send");
			java.io.File share = new java.io.File(getCacheDir(), "share");
			wipe(send, before);
			wipe(share, before);
		}).start();
	}

	private static void wipe(java.io.File dir, long before) {
		java.io.File[] files = dir.listFiles();
		if (files == null) {
			return;
		}
		for (java.io.File f : files) {
			if (f.isDirectory()) {
				wipe(f, before);
			}
			if (f.lastModified() < before) {
				//noinspection ResultOfMethodCallIgnored
				f.delete();
			}
		}
	}

	private static final int REQ_NOTIFY = 4242;

	private void askNotificationPermission() {
		if (android.os.Build.VERSION.SDK_INT < 33) {
			return;
		}
		if (checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS)
				== android.content.pm.PackageManager.PERMISSION_GRANTED) {
			return;
		}
		try {
			requestPermissions(new String[]{android.Manifest.permission.POST_NOTIFICATIONS},
					REQ_NOTIFY);
		} catch (Exception ignored) {
		}
	}

	@Override
	protected void onNewIntent(android.content.Intent intent) {
		super.onNewIntent(intent);
		setIntent(intent);
		if (intent != null && intent.getAction() != null
				&& (android.content.Intent.ACTION_SEND.equals(intent.getAction())
					|| android.content.Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction()))) {
			shareLaunch = true;
			pickerShown = false;
		}
		captureShare(intent);
		tab(TAB_SEND);
	}

	@Override
	protected void onSaveInstanceState(android.os.Bundle out) {
		super.onSaveInstanceState(out);
		ArrayList<String> staged = new ArrayList<>();
		for (Uri u : pendingUris) {
			staged.add(u.toString());
		}
		out.putStringArrayList("pending", staged);
		out.putStringArrayList("pickNodeIds", new ArrayList<>(lastPick));
		out.putString(STATE_TAB, TAB_KEYS[currentTab]);
	}

	@Override
	protected void onRestoreInstanceState(android.os.Bundle in) {
		super.onRestoreInstanceState(in);
		ArrayList<String> staged = in.getStringArrayList("pending");
		if (staged != null) {
			for (String s : staged) {
				try {
					pendingUris.add(Uri.parse(s));
				} catch (Exception ignored) {
				}
			}
		}
		ArrayList<String> pick = in.getStringArrayList("pickNodeIds");
		if (pick != null && !pick.isEmpty()) {
			lastPick.clear();
			lastPick.addAll(pick);
		}
	}

	@Override
	protected void onResume() {
		super.onResume();
		refreshVisibleBypass();
		refresh();
		startPolling();
	}

	@Override
	protected void onPause() {
		super.onPause();
		stopPolling();
	}

	@Override
	protected void onDestroy() {
		super.onDestroy();
		if (networkCallback != null) {
			ConnectivityManager cm = getSystemService(ConnectivityManager.class);
			cm.unregisterNetworkCallback(networkCallback);
			networkCallback = null;
		}
		ui.removeCallbacksAndMessages(null);
	}

	private void captureShare(android.content.Intent in) {
		if (in == null || in.getAction() == null) {
			return;
		}
		String a = in.getAction();
		if (android.content.Intent.ACTION_SEND.equals(a)) {
			android.net.Uri u = in.getParcelableExtra(android.content.Intent.EXTRA_STREAM);
			if (u == null) {
				Object raw = in.getExtras() == null ? null
						: in.getExtras().get(android.content.Intent.EXTRA_STREAM);
				if (raw instanceof String && !((String) raw).isEmpty()) {
					try {
						u = android.net.Uri.parse((String) raw);
					} catch (Exception ignored) {
						u = null;
					}
				}
			}
			if (u != null) {
				pendingUris.add(u);
			} else {
				addSharedText(in.getStringExtra(android.content.Intent.EXTRA_TEXT));
			}
		} else if (android.content.Intent.ACTION_SEND_MULTIPLE.equals(a)) {
			ArrayList<android.net.Uri> list =
					in.getParcelableArrayListExtra(android.content.Intent.EXTRA_STREAM);
			if (list != null) {
				pendingUris.addAll(list);
			}
			addSharedText(in.getStringExtra(android.content.Intent.EXTRA_TEXT));
		}
		if (!pendingUris.isEmpty()) {
			refresh();
		}
	}

	private void addSharedText(String text) {
		if (text == null || text.trim().isEmpty()) {
			return;
		}
		try {
			java.io.File dir = new java.io.File(getCacheDir(), "share");
			if (!dir.exists() && !dir.mkdirs()) {
				return;
			}
			java.io.File f = new java.io.File(dir, "shared-" + System.currentTimeMillis() + ".txt");
			try (java.io.OutputStream os = new java.io.FileOutputStream(f)) {
				os.write(text.getBytes("UTF-8"));
			}
			pendingUris.add(android.net.Uri.fromFile(f));
		} catch (Exception ignored) {
		}
	}

	private static int restoreTab(Bundle saved) {
		if (saved == null) {
			return TAB_SEND;
		}
		if (saved.containsKey(STATE_TAB)) {
			int tab = Arrays.asList(TAB_KEYS).indexOf(saved.getString(STATE_TAB));
			return tab >= 0 ? tab : TAB_SEND;
		}
		if (saved.containsKey("mainTabIndex")) {
			switch (saved.getInt("mainTabIndex", 0)) {
				case 1: return TAB_SETTINGS;
				case 2: return TAB_SYSTEM;
				default: return TAB_SEND;
			}
		}
		// Map a saved DNS tab from the old layout to Settings.
		switch (saved.getInt("tab", 0)) {
			case 1:
			case 2: return TAB_SETTINGS;
			case 3: return TAB_SYSTEM;
			default: return TAB_SEND;
		}
	}

	private void tab(int n) {
		if (n < 0 || n >= navs.length) {
			n = TAB_SEND;
		}
		if (!tabAvailable(n)) {
			FloatingNavHost bar = findViewById(R.id.navBar);
			bar.select(currentTab, true);
			styleTabs(currentTab);
			return;
		}
		int prev = currentTab;
		currentTab = n;
		ScrollView[] scrolls = {
				findViewById(R.id.scrollSend),
				findViewById(R.id.scrollBypass),
				findViewById(R.id.scrollSettings),
				findViewById(R.id.scrollSystem),
		};
		PageHost host = findViewById(R.id.pageHost);
		host.bind(this, scrolls[n]);
		boolean moved = prev != n;

		for (int i = 0; i < scrolls.length; i++) {
			boolean on = i == n;
			navs[i].setSelected(on);
		}
		styleTabs(n);
		FloatingNavHost bar = findViewById(R.id.navBar);
		bar.select(n, moved);

		if (moved) {
			// The old page leaves in the direction the gesture was going and
			// the new one arrives from the opposite edge. A hard cut used to
			// read as a flicker on a dark page; a short directional slide
			// tells the eye where it just went.
			final int epoch = ++tabEpoch;
			final ScrollView old = scrolls[prev];
			final ScrollView now = scrolls[n];
			int dir = n > prev ? 1 : -1;
			for (int i = 0; i < scrolls.length; i++) {
				scrolls[i].animate().cancel();
				scrolls[i].setTranslationY(0f);
				if (i != n && i != prev) {
					scrolls[i].setVisibility(View.GONE);
					scrolls[i].setAlpha(1f);
					scrolls[i].setTranslationX(0f);
				}
			}
			old.setVisibility(View.VISIBLE);
			old.setAlpha(1f);
			old.setTranslationX(0f);
			now.setVisibility(View.VISIBLE);
			now.setAlpha(0f);
			now.setTranslationX(dir * dp(34));
			old.animate().alpha(0f).translationX(-dir * dp(20))
					.setDuration(150).setInterpolator(Ui.STANDARD)
					.withEndAction(() -> {
						if (epoch != tabEpoch) {
							return;
						}
						old.setVisibility(View.GONE);
						old.setAlpha(1f);
						old.setTranslationX(0f);
					}).start();
			now.animate().alpha(1f).translationX(0f)
					.setStartDelay(60).setDuration(300)
					.setInterpolator(Ui.EMPHASIZED).start();
		} else {
			tabEpoch++;
			for (int i = 0; i < scrolls.length; i++) {
				scrolls[i].animate().cancel();
				scrolls[i].setAlpha(1f);
				scrolls[i].setTranslationX(0f);
				scrolls[i].setVisibility(i == n ? View.VISIBLE : View.GONE);
			}
		}
		if (n == TAB_BYPASS && (moved || bypassScreen == null)) refreshVisibleBypass();
		buildVisible();
	}

	/** A scrub previews the selection without loading any intermediate page. */
	private void styleTabs(int index) {
		for (int i = 0; i < navs.length; i++) {
			boolean on = i == index;
			int color = on ? Theme.primary : Theme.text;
			ImageView icon = navs[i].findViewById(R.id.navIcon);
			if (icon != null) icon.setColorFilter(color);
			TextView label = (TextView) navs[i].findViewById(R.id.navLabel);
			if (label != null) {
				label.setTextColor(color);
				label.setTypeface(null, on
						? android.graphics.Typeface.BOLD
						: android.graphics.Typeface.NORMAL);
				label.setAlpha(on ? 1f : 0.92f);
			}
		}
	}

	/**
	 * The manifest handles this configuration itself so a rotation does not
	 * cost a full restart, but the theme is one of the things that changed.
	 * When the palette follows the system, the activity has to be rebuilt.
	 */
	@Override
	public void onConfigurationChanged(Configuration cfg) {
		super.onConfigurationChanged(cfg);
		// uiMode is handled here so a rotation does not restart the app, but
		// that also means the system flipping light/dark does not restart it.
		// Rebuild only when the resolved darkness actually changed.
		if (Theme.mode(this) == Theme.MODE_SYSTEM
				&& Theme.darkNow(this) != Theme.isDark) {
			recreate();
		}
	}

	/**
	 * Paint the parts of the layout that were inflated from XML.
	 *
	 * <p>The layout is static XML and its colours are first-frame fallbacks;
	 * every surface with a generated colour is set here, once, before the
	 * screens are built. Anything built in code reads {@link Theme} directly.
	 */
	private void styleChrome() {
		View root = findViewById(R.id.root);
		if (root != null) {
			root.setBackgroundColor(Theme.surface);
		}
		if (statusView != null) {
			statusView.setTextColor(Theme.text);
		}
		View pull = findViewById(R.id.pullSpinner);
		if (pull instanceof ImageView) {
			((ImageView) pull).setColorFilter(Theme.accent);
		}

		View navBar = findViewById(R.id.navBar);
		if (navBar != null) {
			navBar.setBackground(Ui.navBg(this));
			navBar.setClipToOutline(true);
			navBar.setElevation(dp(8));
		}
		View indicator = findViewById(R.id.navIndicator);
		if (indicator != null) {
			indicator.setBackground(Ui.navLens(this));
		}
	}


	private void openTaildropFolder() {
		// A folder the user picked through SAF is best opened through the URI
		// the picker handed us: the system Files app already has that grant,
		// and it works on an SD card as well. The default folder has no such
		// grant, so it goes through the provider this app owns.
		String saved = Store.receiveUri(this);
		try {
			Intent i;
			if (saved != null) {
				i = new Intent(Intent.ACTION_VIEW)
						.setDataAndType(Uri.parse(saved),
								android.provider.DocumentsContract.Document.MIME_TYPE_DIR)
						.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
								| Intent.FLAG_GRANT_WRITE_URI_PERMISSION
								| Intent.FLAG_ACTIVITY_NEW_TASK);
			} else {
				i = new Intent(Intent.ACTION_VIEW)
						.setDataAndType(TailscaleDocuments.rootUri(),
								android.provider.DocumentsContract.Document.MIME_TYPE_DIR)
						.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
								| Intent.FLAG_ACTIVITY_NEW_TASK);
			}
			startActivity(i);
		} catch (Exception e) {
			// No document browser handled the URI. The folder is still there,
			// so say where it is rather than only that this failed.
			toast(Store.receivePath(this));
		}
	}

	/** The receive folder, explained and changeable in one small sheet. */
	private void showReceiveFolderSheet() {
		Sheet s = Sheet.bottom(this)
				.title(getString(R.string.receive_folder_title))
				.message(getString(R.string.receive_folder_body) + "\n\n"
						+ Store.receivePath(this), true);
		s.primary(getString(R.string.receive_folder_choose),
				this::pickReceiveFolder);
		s.secondary(getString(R.string.receive_folder_reset),
				this::resetReceiveFolder);
		s.show();
	}

	private void pickReceiveFolder() {
		Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
		i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
				| Intent.FLAG_GRANT_WRITE_URI_PERMISSION
				| Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
				| Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
		try {
			startActivityForResult(i, REQ_TREE);
		} catch (Exception e) {
			toast(getString(R.string.receive_folder_bad));
		}
	}

	private void adoptReceiveTree(Uri tree) {
		String path = treeToPath(tree);
		if (path == null) {
			toast(getString(R.string.receive_folder_bad));
			return;
		}
		try {
			getContentResolver().takePersistableUriPermission(tree,
					Intent.FLAG_GRANT_READ_URI_PERMISSION
							| Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
		} catch (Exception ignored) {
			// The path is still usable: the receiver writes as root, and the
			// stored tree URI is only for opening the folder in Files.
		}
		Store.setReceive(this, path, tree.toString());
		writeReceiveDir(path, true);
	}

	private void resetReceiveFolder() {
		Store.clearReceive(this);
		writeReceiveDir(Store.defaultDir().getAbsolutePath(), false);
		toast(getString(R.string.receive_folder_reset_done));
		dirty[TAB_SYSTEM] = true;
		buildVisible();
	}

	/**
	 * Tell the module where to put files, then restart only the receiver.
	 *
	 * <p>The daemon keeps running: the destination is read by
	 * {@code tailscaled.receive} when it starts, so a restart of that one
	 * script is enough. The supervisor would notice the dead receiver within
	 * thirty seconds, but waiting half a minute after choosing a folder
	 * makes the choice look ignored.
	 */
	private void writeReceiveDir(final String path, final boolean announce) {
		final String label = Store.receiveLabel(this);
		new Thread(() -> {
			String fail = null;
			try {
				if (announce) {
					String q = shQuote(path);
					Root.sh("mkdir -p " + q
							+ " && printf '%s\\n' " + q
							+ " > /data/adb/tailscale/taildrop.dir"
							+ " && chmod 600 /data/adb/tailscale/taildrop.dir");
				} else {
					Root.sh("rm -f /data/adb/tailscale/taildrop.dir");
				}
				Root.sh("( /data/adb/tailscale/scripts/tailscaled.receive stop"
						+ " >/dev/null 2>&1;"
						+ " /data/adb/tailscale/scripts/tailscaled.receive run"
						+ " </dev/null >>/data/adb/tailscale/run/runs.log 2>&1 & )");
			} catch (Exception e) {
				fail = errorText(e);
			}
			final String why = fail;
			ui.post(() -> {
				if (why != null) {
					toast(getString(R.string.receive_folder_failed, why));
				} else if (announce) {
					toast(getString(R.string.receive_folder_changed, label));
				}
				dirty[TAB_SYSTEM] = true;
				buildVisible();
			});
		}).start();
	}

	/** Turn a SAF tree into a filesystem path the root receiver can write. */
	private static String treeToPath(Uri tree) {
		try {
			String id = android.provider.DocumentsContract.getTreeDocumentId(tree);
			if (id == null || id.isEmpty()) {
				return null;
			}
			int colon = id.indexOf(':');
			String volume = colon < 0 ? "primary" : id.substring(0, colon);
			String rel = colon < 0 ? id : id.substring(colon + 1);
			String base;
			if ("primary".equalsIgnoreCase(volume) || "emulated".equalsIgnoreCase(volume)) {
				base = android.os.Environment.getExternalStorageDirectory()
						.getAbsolutePath();
			} else if ("home".equalsIgnoreCase(volume)) {
				base = android.os.Environment.getExternalStorageDirectory()
						.getAbsolutePath() + "/Documents";
			} else {
				base = "/storage/" + volume;
			}
			String path = new java.io.File(base, rel).getCanonicalPath();
			return path.startsWith("/storage/") ? path : null;
		} catch (Exception e) {
			return null;
		}
	}

	private static String shQuote(String s) {
		return "'" + s.replace("'", "'\\''") + "'";
	}

	void drawPull(ScrollView page, float distance, int trigger) {
		float pull = distance > trigger ? trigger + (distance - trigger) * 0.18f : distance;
		page.setTranslationY(pull);
		float progress = Math.min(1f, distance / dp(40));
		ImageView spin = pullSpinner;
		spin.clearAnimation();
		spin.animate().cancel();
		spin.setVisibility(View.VISIBLE);
		spin.setAlpha(Math.min(1f, progress * 1.6f));
		spin.setTranslationY((progress - 1f) * dp(38));
		spin.setRotation(progress * 300f);
		float scale = 0.72f + progress * 0.28f;
		spin.setScaleX(scale);
		spin.setScaleY(scale);
	}

	void finishPull(ScrollView page, boolean fire) {
		settle(pullSpinner, page, fire);
		if (fire) manualRefresh();
	}

	/** Move one tab in the direction of a finished horizontal swipe. */
	void swipeTab(int direction) {
		int next = currentTab + direction;
		if (next < 0 || next >= navs.length) {
			// Keep the bar stationary at either end of a page swipe.
			navs[currentTab].performHapticFeedback(android.view.HapticFeedbackConstants.CLOCK_TICK);
			return;
		}
		tab(next);
	}

	private void settle(ImageView spin, android.view.View content, boolean fired) {
		content.animate().translationY(0f)
				.setInterpolator(new android.view.animation.DecelerateInterpolator(1.6f))
				.setDuration(220).start();
		if (spin == null) {
			return;
		}
		spin.animate().cancel();
		if (fired) {
			spin.animate().translationY(0f).setDuration(180).start();
			spin.postDelayed(() -> {
				if (spin.getVisibility() == View.VISIBLE) {
					spin.startAnimation(spinLoop());
				}
			}, 180);
		} else {
			spin.animate().translationY(0f).alpha(0f).setDuration(160)
					.withEndAction(() -> {
						spin.clearAnimation();
						spin.setVisibility(View.INVISIBLE);
						spin.setRotation(0f);
					}).start();
		}
	}

	private android.view.animation.Animation spinLoop() {
		android.view.animation.RotateAnimation a = new android.view.animation.RotateAnimation(
				0f, 360f,
				android.view.animation.Animation.RELATIVE_TO_SELF, 0.5f,
				android.view.animation.Animation.RELATIVE_TO_SELF, 0.5f);
		a.setDuration(760);
		a.setRepeatCount(android.view.animation.Animation.INFINITE);
		a.setInterpolator(new android.view.animation.LinearInterpolator());
		return a;
	}

	private void hidePullSpinner() {
		if (pullSpinner == null) {
			return;
		}
		pullSpinner.clearAnimation();
		pullSpinner.animate().alpha(0f).setDuration(160)
				.withEndAction(() -> {
					pullSpinner.setVisibility(View.INVISIBLE);
					pullSpinner.setRotation(0f);
				}).start();
	}

	private void applyWindowInsets() {
		final View header = findViewById(R.id.header);
		final View navBar = findViewById(R.id.navBar);
		final int baseTop = header.getPaddingTop();
		final int baseLeft = header.getPaddingLeft();
		final int baseRight = header.getPaddingRight();
		header.setOnApplyWindowInsetsListener((v, insets) -> {
			int top = 0;
			int bottom = 0, left = 0, right = 0;
			if (android.os.Build.VERSION.SDK_INT >= 30) {
				android.graphics.Insets bars = insets.getInsets(
						android.view.WindowInsets.Type.systemBars()
								| android.view.WindowInsets.Type.displayCutout());
				top = bars.top;
				bottom = bars.bottom;
				left = bars.left;
				right = bars.right;
			} else {
				top = insets.getSystemWindowInsetTop();
				bottom = insets.getSystemWindowInsetBottom();
				left = insets.getSystemWindowInsetLeft();
				right = insets.getSystemWindowInsetRight();
			}
			v.setPadding(baseLeft + left, baseTop + top, baseRight + right,
					v.getPaddingBottom());
			if (navBar != null && navBar.getLayoutParams()
					instanceof ViewGroup.MarginLayoutParams) {
				ViewGroup.MarginLayoutParams lp =
						(ViewGroup.MarginLayoutParams) navBar.getLayoutParams();
				int gap = dp(14);
				if (lp.bottomMargin != bottom + gap || lp.leftMargin != left + gap
						|| lp.rightMargin != right + gap) {
					lp.bottomMargin = bottom + gap;
					lp.leftMargin = left + gap;
					lp.rightMargin = right + gap;
					reserveNavSpace(navBar);
					navBar.requestLayout();
				}
			}
			return insets;
		});
		navBar.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> reserveNavSpace(v));
		header.requestApplyInsets();
	}

	// Give the last row of every page enough scroll range to clear the overlay.
	private void reserveNavSpace(View bar) {
		int gap = bar.getHeight() + ((ViewGroup.MarginLayoutParams) bar.getLayoutParams()).bottomMargin + dp(16);
		for (View page : new View[]{pSend, pBypass, pSettings, pSystem}) {
			if (page.getPaddingBottom() != gap) {
				page.setPadding(page.getPaddingLeft(), page.getPaddingTop(), page.getPaddingRight(), gap);
			}
		}
	}

	private boolean tabAvailable(int index) {
		return !statusRecovery || index == TAB_SEND || index == TAB_BYPASS;
	}

	private void setStatusRecovery(boolean recovery) {
		statusRecovery = recovery;
		for (int i = 0; i < navs.length; i++) {
			boolean available = tabAvailable(i);
			navs[i].setEnabled(available);
			navs[i].setAlpha(available ? 1f : 0.42f);
		}
	}

	private void refreshVisibleBypass() {
		if (currentTab != TAB_BYPASS) return;
		// These rules are local. They do not depend on the Tailscale status snapshot.
		if (bypassScreen == null) bypassScreen = BypassScreen.mountList(this, pBypass);
		bypassScreen.load();
	}

	private void manualRefresh() {
		refreshVisibleBypass();
		startPolling();
		refresh();
	}

	private void render(JSONObject st) {
		((ScrollView) findViewById(R.id.scrollSend)).setFillViewport(false);
		pSend.setGravity(Gravity.NO_GRAVITY);
		setStatusRecovery(false);
		applyHeader(st);

		indexPeers(st);

		Arrays.fill(dirty, true);
		buildVisible();
	}

	/** Re-index the peer list from a fresh status document. */
	private void indexPeers(JSONObject st) {
		peerList = Api.peersFrom(st);
		peers.clear();
		onlinePeers.clear();
		for (Api.Peer p : peerList) {
			if (p.id.isEmpty() || p.ip.isEmpty()) continue;
			peers.put(p.id, p);
			if (p.online) {
				onlinePeers.add(p.id);
			}
		}
		chosen.retainAll(onlinePeers);
	}

	/** Rebuild only the tab on screen, and only when it is stale. */
	private void buildVisible() {
		if (status == null) {
			return;
		}
		switch (currentTab) {
			case TAB_SEND:
				if (dirty[TAB_SEND]) {
					buildSend();
					dirty[TAB_SEND] = false;
				}
				break;
			case TAB_SETTINGS:
				if (dirty[TAB_SETTINGS]) {
					buildSettings(status);
					dirty[TAB_SETTINGS] = false;
				}
				break;
			case TAB_SYSTEM:
				if (dirty[TAB_SYSTEM]) {
					buildSystem(status);
					dirty[TAB_SYSTEM] = false;
				}
				break;
			default:
				break;
		}
	}


	private void refresh() {
		if (refreshing) {
			refreshAgain = true;
			return;
		}
		refreshing = true;
		new Thread(() -> {
			JSONObject st = null;
			String err = null;
			try {
				st = Api.status();
			} catch (Api.ApiBroken e) {
				err = "module: " + e.getMessage();
			} catch (Api.Slow e) {
				err = "timeout: " + e.getMessage();
			} catch (Root.Denied e) {
				err = getString(R.string.need_root_short);
			} catch (Exception e) {
				err = "module: " + e.getMessage();
			}

			final JSONObject fSt = st;
			final String fErr = err;
			ui.post(() -> {
				refreshing = false;
				status = fSt;
				adbWireless = Api.adbWirelessOn(fSt);
				hidePullSpinner();
				if (fSt == null) {
					renderOffline(fErr);
				} else {
					render(fSt);
				}
				if (refreshAgain) {
					refreshAgain = false;
					refresh();
				}
			});

			if (st == null) {
				return;
			}
			final JSONObject stFinal = st;
			if (System.currentTimeMillis() - lastUpdateCheck < UPDATE_CHECK_MIN_MS) {
				return;
			}
			lastUpdateCheck = System.currentTimeMillis();
			new Thread(() -> {
				try {
					final String latest = Api.updateCheck();
					final String cur = stFinal.optString("version", "");
					if (latest != null && !latest.isEmpty() && !latest.equals(cur)) {
						latestVersion = latest;
						ui.post(this::paintUpdateRow);
					}
				} catch (Exception ignored) {
				}
			}).start();
		}).start();
	}

	private static final long UPDATE_CHECK_MIN_MS = 3600_000L;
	private long lastUpdateCheck;

	private void applyHeader(JSONObject st) {
		String backend = st.optString("backend", "");
		JSONObject self = st.optJSONObject("self");
		int label;
		int color;
		if (!daemonUp(st)) {
			label = R.string.stopped;
			color = Theme.err;
		} else if ("NeedsLogin".equals(backend) || "NeedsMachineAuth".equals(backend)) {
			label = R.string.not_signed_in;
			color = Theme.warn;
		} else if (!signedIn(st)) {
			label = R.string.connecting;
			color = Theme.warn;
		} else if (self == null || !self.optBoolean("online", false)) {
			label = R.string.state_no_internet;
			color = Theme.warn;
		} else {
			label = R.string.connected;
			color = Theme.ok;
		}
		setHeaderStatus(label, color);

		if (supervisorSub != null) {
			supervisorSub.setText(supervisorUp(st)
					? getString(R.string.supervisor_running)
					: getString(R.string.supervisor_stopped));
		}
	}

	private void setHeaderStatus(int label, int color) {
		statusView.setText(label);
		dotView.getBackground().mutate().setTint(color);
	}

	private final Runnable poll = new Runnable() {
		@Override
		public void run() {
			if (polling) {
				ui.postDelayed(this, POLL_MS);
				return;
			}
			polling = true;
			new Thread(() -> {
				JSONObject st = null;
				try {
					st = Api.status();
				} catch (Exception ignored) {
				}
				final JSONObject fSt = st;
				final String sig = bodySignature(st);
				ui.post(() -> {
					polling = false;
					if (fSt != null) {
						if (statusRecovery) {
							status = fSt;
							adbWireless = Api.adbWirelessOn(fSt);
							lastBodySignature = sig;
							render(fSt);
							return;
						}
						applyHeader(fSt);
						if (!sig.equals(lastBodySignature)) {
							lastBodySignature = sig;
							status = fSt;
							indexPeers(fSt);
							Arrays.fill(dirty, true);
							buildVisible();
						}
					}
				});
			}).start();
			ui.postDelayed(this, POLL_MS);
		}
	};

	private String lastBodySignature = "\u0000none";

	private String bodySignature(JSONObject st) {
		if (st == null) {
			return "";
		}
		StringBuilder sb = new StringBuilder();
		sb.append(st.optString("backend")).append('|');
		sb.append(st.optString("daemon")).append('|');
		sb.append(st.optString("supervisor")).append('|');
		sb.append(st.optString("version")).append('|');
		sb.append(st.optString("module")).append('|');
		JSONObject self = st.optJSONObject("self");
		if (self != null) {
			sb.append(self.optString("host")).append('|')
					.append(self.optJSONArray("tailscaleIPs")).append('|');
		}
		JSONObject tailnet = st.optJSONObject("tailnet");
		sb.append(tailnet == null ? "" : tailnet.optString("name")).append('|');
		JSONObject exitNode = st.optJSONObject("exitNode");
		if (exitNode != null) {
			sb.append(exitNode.optString("ip")).append('|')
					.append(exitNode.optBoolean("online")).append('|');
		}
		for (Api.Peer p : Api.peersFrom(st)) {
			sb.append(p.id).append(':').append(p.os).append(':').append(p.name).append(':').append(p.ip).append(':')
					.append(p.online).append(',');
		}
		return sb.toString();
	}

	private void rebuildVisible() {
		dirty[currentTab] = true;
		buildVisible();
	}

	private void registerNetworkWatcher() {
		if (networkCallback != null) {
			return;
		}
		ConnectivityManager cm = getSystemService(ConnectivityManager.class);
		if (cm == null) {
			return;
		}
		NetworkRequest req = new NetworkRequest.Builder()
				.addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
				.addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_RESTRICTED)
				.build();
		networkCallback = new ConnectivityManager.NetworkCallback() {
			@Override public void onAvailable(Network network) {
				ui.post(MainActivity.this::manualRefresh);
			}
			@Override public void onLost(Network network) {
				ui.post(MainActivity.this::manualRefresh);
			}
		};
		cm.registerNetworkCallback(req, networkCallback);
	}

	private void startPolling() {
		ui.removeCallbacks(poll);
		ui.postDelayed(poll, POLL_MS);
	}

	private void stopPolling() {
		ui.removeCallbacks(poll);
	}

	private void renderOffline(String err) {
		// Three different failures, three different screens. A command that
		// timed out is neither "no root" nor "module broken": root works and
		// the module is installed, the daemon was simply too slow to answer.
		// Saying "reflash the module" for that sends people to fix something
		// that is not broken.
		boolean slow = err != null && err.startsWith("timeout:");
		String detail = slow ? err.substring("timeout:".length()).trim() : err;
		boolean noRoot = !slow && !(detail != null && detail.startsWith("module"));

		setHeaderStatus(slow ? R.string.daemon_slow_short
				: noRoot ? R.string.need_root_short : R.string.module_broken_short,
				slow || noRoot ? Theme.warn : Theme.err);

		// Send hosts the recovery action. Keep the local Bypass tab available
		// even when the daemon status cannot be read.
		status = null;
		setStatusRecovery(true);
		if (!tabAvailable(currentTab)) tab(TAB_SEND);
		pSend.removeAllViews();
		pSettings.removeAllViews();
		pSystem.removeAllViews();
		switches.clear();
		sendBtn = null;
		updateRow = null;
		updateTitle = null;
		updateSub = null;
		supervisorSub = null;

		LinearLayout box = new LinearLayout(this);
		box.setOrientation(LinearLayout.VERTICAL);
		box.setGravity(Gravity.CENTER_HORIZONTAL);

		ImageView mark = new ImageView(this);
		mark.setImageResource(noRoot ? R.drawable.ic_lock : R.drawable.ic_system);
		mark.setColorFilter(slow ? Theme.warn
				: noRoot ? Theme.text2 : Theme.err);
		mark.setContentDescription(getString(slow ? R.string.daemon_slow_short
				: noRoot ? R.string.grant_root : R.string.module_broken_short));
		LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(dp(62), dp(62));
		llp.bottomMargin = dp(26);
		box.addView(mark, llp);

		TextView title = new TextView(this);
		title.setText(slow ? R.string.daemon_slow_title
				: noRoot ? R.string.grant_root_title : R.string.module_broken_title);
		title.setTextColor(Theme.text);
		title.setTextSize(26);
		title.setGravity(Gravity.CENTER);
		title.setLineSpacing(dp(4), 1f);
		title.setTypeface(null, android.graphics.Typeface.BOLD);
		box.addView(title);

		TextView body = new TextView(this);
		body.setText(slow ? R.string.daemon_slow_body
				: noRoot ? R.string.grant_root_body : R.string.module_broken_body);
		body.setTextColor(Theme.text2);
		body.setTextSize(15);
		body.setGravity(Gravity.CENTER);
		body.setLineSpacing(dp(6), 1f);
		LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		blp.topMargin = dp(16);
		blp.leftMargin = dp(12);
		blp.rightMargin = dp(12);
		box.addView(body, blp);

		TextView open = Ui.button(this,
				getString(noRoot ? R.string.open_root_manager : R.string.retry), true);
		open.setOnClickListener(v -> {
			if (noRoot) {
				openRootManager();
				return;
			}
			// The module may have been reflashed while this screen was up.
			setHeaderStatus(R.string.loading, Theme.hint);
			refresh();
		});
		LinearLayout.LayoutParams olp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, dp(54));
		olp.topMargin = dp(28);
		olp.leftMargin = dp(8);
		olp.rightMargin = dp(8);
		box.addView(open, olp);

		if (noRoot) {
			TextView back = new TextView(this);
			back.setText(R.string.grant_root_back);
			back.setTextColor(Theme.hint);
			back.setTextSize(13);
			back.setGravity(Gravity.CENTER);
			back.setPadding(dp(16), dp(16), dp(16), dp(0));
			back.setLineSpacing(dp(3), 1f);
			box.addView(back);
		}

		if (detail != null && !detail.isEmpty()
				&& !detail.equals(getString(R.string.need_root_short))) {
			TextView why = new TextView(this);
			why.setText(detail);
			why.setTextColor(Theme.hint);
			why.setTextSize(10);
			why.setGravity(Gravity.CENTER);
			why.setPadding(dp(20), dp(20), dp(20), dp(20));
			why.setLineSpacing(dp(2), 1f);
			box.addView(why);
		}

		LinearLayout.LayoutParams boxLp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		pSend.addView(box, boxLp);
	}

	private static boolean daemonUp(JSONObject st) {
		return st != null && "running".equals(st.optString("daemon", ""));
	}

	private static boolean supervisorUp(JSONObject st) {
		return st != null && "running".equals(st.optString("supervisor", ""));
	}

	private static boolean signedIn(JSONObject st) {
		return st != null && "Running".equals(st.optString("backend", ""));
	}


	private void buildSend() {
		pSend.removeAllViews();
		switches.clear();

		if (chosen.isEmpty() && !defaultTargets.isEmpty()) {
			for (String n : defaultTargets.split(",")) {
				if (onlinePeers.contains(n)) {
					chosen.add(n);
				}
			}
		}

		if (!daemonUp(status)) {
			stoppedCard();
		} else if (!signedIn(status)) {
			signInCard();
		}

		LinearLayout t = group(pSend, getString(R.string.choose_devices),
				peerList.isEmpty() ? null
						: getString(R.string.send_online, onlinePeers.size()));
		if (peerList.isEmpty()) {
			emptyPeers(t);
		} else {
			if (onlinePeers.size() > 1) {
				t.addView(selectTools());
			}
			for (Api.Peer p : peerList) {
				line(t);
				t.addView(peerRow(p));
			}
		}

		LinearLayout content = group(pSend, getString(R.string.send_content));
		content.setPadding(dp(12), dp(10), dp(12), dp(12));
		if (!pendingUris.isEmpty()) {
			pendingCard(content);
			line(content);
		}

		// File selection and text transfer share the selected recipients above.
		sendBtn = Ui.tonal(this, getString(R.string.send_files));
		sendBtn.setCompoundDrawablePadding(dp(10));
		sendBtn.setOnClickListener(v -> onSendPressed());
		Ui.pressable(sendBtn);
		LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, dp(52));
		slp.topMargin = dp(2);
		content.addView(sendBtn, slp);
		if (signedIn(status)) {
			line(content);
			addClipboard(content);
		}

		updateSendButton();
	}

	/** Read-only overview; actions stay in their existing groups below. */
	private void systemHero(JSONObject st) {
		LinearLayout hero = Ui.heroCard(this);
		hero.setPadding(dp(16), dp(14), dp(16), dp(16));
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.topMargin = dp(4);
		pSystem.addView(hero, lp);

		JSONObject self = st.optJSONObject("self");
		String host = self == null ? "" : self.optString("host", "");
		LinearLayout top = new LinearLayout(this);
		top.setGravity(Gravity.CENTER_VERTICAL);
		LinearLayout titles = col();
		titles.addView(Ui.eyebrow(this, getString(R.string.system_overview)));
		TextView name = Ui.label(this,
				host.isEmpty() ? getString(R.string.this_device) : host, 22f, Theme.text);
		name.setTypeface(null, android.graphics.Typeface.BOLD);
		name.setMaxLines(2);
		name.setEllipsize(android.text.TextUtils.TruncateAt.END);
		titles.addView(name);
		top.addView(titles, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		top.addView(iconButton(R.drawable.ic_refresh, Theme.text2, R.string.refresh,
				v -> manualRefresh()), new LinearLayout.LayoutParams(dp(48), dp(48)));
		hero.addView(top);

		LinearLayout network = col();
		LinearLayout.LayoutParams networkLp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		networkLp.topMargin = dp(12);
		hero.addView(network, networkLp);
		overviewRow(network, R.string.ipv4, tsAddress(st, false), true);
		overviewRow(network, R.string.ipv6, tsAddress(st, true), true);
		JSONObject exit = st.optJSONObject("exitNode");
		if (exit != null) {
			String ip = exit.optString("ip", "");
			String description = ip.isEmpty() ? "" : ip
					+ (exit.optBoolean("online") ? "" : "  ·  " + getString(R.string.peer_offline));
			overviewRow(network, R.string.system_exit_node, description, false);
		}

		boolean daemon = daemonUp(st);
		boolean supervisor = supervisorUp(st);
		String backend = backendLabel(st.optString("backend", ""));
		hero.addView(overviewBand(
				overviewValue(R.string.backend, backend,
						signedIn(st) ? Theme.success : Theme.text),
				overviewValue(R.string.daemon, getString(daemon ? R.string.backend_run
						: R.string.backend_stop), daemon ? Theme.success : Theme.warn),
				overviewValue(R.string.supervisor, getString(supervisor ? R.string.backend_run
						: R.string.backend_stop), supervisor ? Theme.success : Theme.warn)));
	}

	private LinearLayout overviewBand(View... values) {
		LinearLayout band = new LinearLayout(this);
		band.setOrientation(LinearLayout.HORIZONTAL);
		band.setPadding(dp(10), dp(8), dp(10), dp(8));
		band.setBackground(Ui.rounded(this, Theme.surfaceContainerHigh, 16));
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.topMargin = dp(10);
		band.setLayoutParams(lp);
		for (View value : values) {
			band.addView(value, new LinearLayout.LayoutParams(0,
					ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		}
		return band;
	}

	private LinearLayout overviewValue(int label, String value, int color) {
		LinearLayout cell = col();
		cell.setPadding(dp(4), dp(2), dp(4), dp(2));
		cell.addView(Ui.label(this, getString(label), 11f, Theme.text2));
		TextView text = Ui.label(this, value.isEmpty() ? "—" : value, 13f, color);
		text.setTypeface(null, android.graphics.Typeface.BOLD);
		text.setPadding(0, dp(3), 0, 0);
		cell.addView(text);
		return cell;
	}

	private void overviewRow(LinearLayout parent, int label, String value, boolean address) {
		LinearLayout row = new LinearLayout(this);
		row.setGravity(Gravity.CENTER_VERTICAL);
		LinearLayout contents = overviewValue(label, value, Theme.text);
		contents.setPadding(dp(2), dp(5), 0, dp(5));
		if (address && !value.isEmpty()) {
			TextView ip = (TextView) contents.getChildAt(1);
			ip.setTypeface(android.graphics.Typeface.MONOSPACE);
			ip.setTextDirection(View.TEXT_DIRECTION_LTR);
		}
		row.addView(contents, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		if (address && !value.isEmpty()) {
			View copy = iconButton(R.drawable.ic_copy, Theme.accent, R.string.copy, v -> copy(value));
			copy.setContentDescription(getString(R.string.system_copy_address, getString(label)));
			row.addView(copy, new LinearLayout.LayoutParams(dp(48), dp(48)));
		}
		parent.addView(row);
	}

	/** The device list with nothing in it still has to explain itself. */
	private void emptyPeers(LinearLayout g) {
		LinearLayout box = new LinearLayout(this);
		box.setOrientation(LinearLayout.VERTICAL);
		box.setGravity(Gravity.CENTER_HORIZONTAL);
		box.setPadding(dp(28), dp(36), dp(28), dp(36));

		box.addView(Ui.iconTile(this, R.drawable.ic_device,
				Theme.surfaceContainerHighest, Theme.hint, 56),
				new LinearLayout.LayoutParams(dp(56), dp(56)));

		TextView title = Ui.label(this, getString(R.string.no_peers_short), 18f, Theme.text);
		title.setTypeface(null, android.graphics.Typeface.BOLD);
		title.setGravity(Gravity.CENTER);
		title.setPadding(0, dp(16), 0, 0);
		box.addView(title);

		TextView sub = Ui.label(this, getString(R.string.no_peers_body), 13.5f, Theme.text2);
		sub.setGravity(Gravity.CENTER);
		sub.setLineSpacing(dp(4), 1f);
		sub.setPadding(dp(8), dp(7), dp(8), 0);
		box.addView(sub);

		g.addView(box);
	}

	/** Select all / none, for sending to more than one device. */
	private View selectTools() {
		LinearLayout tools = new LinearLayout(this);
		tools.setOrientation(LinearLayout.HORIZONTAL);
		tools.setGravity(Gravity.CENTER_VERTICAL);
		tools.setPadding(dp(16), dp(11), dp(16), dp(11));

		TextView all = chip(getString(R.string.select_all));
		all.setOnClickListener(v -> {
			chosen.addAll(onlinePeers);
			saveTargets();
			buildSend();
		});
		TextView none = chip(getString(R.string.select_none));
		none.setOnClickListener(v -> {
			chosen.clear();
			saveTargets();
			buildSend();
		});

		tools.addView(all);
		View gap = new View(this);
		tools.addView(gap, new LinearLayout.LayoutParams(0, 1, 1f));
		tools.addView(none);
		return tools;
	}

	/** What is waiting to go: the files that arrived through the share sheet. */
	private void pendingCard(LinearLayout parent) {
		LinearLayout card = new LinearLayout(this);
		card.setOrientation(LinearLayout.HORIZONTAL);
		card.setGravity(Gravity.CENTER_VERTICAL);
		card.setPadding(dp(4), dp(8), dp(4), dp(8));
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		parent.addView(card, lp);

		ImageView icon = new ImageView(this);
		icon.setImageResource(R.drawable.ic_send);
		icon.setColorFilter(Theme.accent);
		icon.setPadding(dp(9), dp(9), dp(9), dp(9));
		icon.setBackground(Ui.rounded(this, Theme.accentDim, 12f));
		LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(dp(40), dp(40));
		ilp.rightMargin = dp(14);
		card.addView(icon, ilp);

		LinearLayout col = col();
		TextView t = Ui.label(this, getString(R.string.pending_ready, pendingUris.size()),
				15f, Theme.text);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		col.addView(t);
		TextView s = Ui.label(this, getString(R.string.pending_hint), 12.5f, Theme.text2);
		s.setPadding(0, dp(3), 0, 0);
		col.addView(s);
		card.addView(col, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		TextView clear = chip(getString(R.string.clear));
		clear.setOnClickListener(v -> {
			pendingUris.clear();
			buildSend();
		});
		card.addView(clear);
	}

	private boolean receivedChecked;

	private void stoppedCard() {
		LinearLayout card = stateCard(R.drawable.ic_power,
				getString(R.string.daemon_stopped_card),
				getString(R.string.daemon_stopped_card_body),
				Theme.error, Theme.errorContainer);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.topMargin = dp(14);
		pSend.addView(card, lp);

		TextView go = Ui.button(this, getString(R.string.start_daemon), true);
		go.setOnClickListener(v -> service("start"));
		Ui.pressable(go);
		LinearLayout.LayoutParams glp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, dp(52));
		glp.topMargin = dp(18);
		card.addView(go, glp);
	}

	private void signInCard() {
		boolean up = daemonUp(status);
		LinearLayout card = stateCard(R.drawable.ic_person,
				getString(R.string.not_signed_in),
				getString(R.string.sign_in_card_body),
				Theme.accent, Theme.primaryContainer);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.topMargin = dp(14);
		pSend.addView(card, lp);

		TextView go = Ui.button(this, getString(R.string.sign_in), true);
		go.setOnClickListener(v -> doLogin());
		Ui.pressable(go);
		LinearLayout.LayoutParams glp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, dp(52));
		glp.topMargin = dp(18);
		card.addView(go, glp);

		if (!up) {
			TextView hint = Ui.label(this, getString(R.string.sign_in_needs_daemon), 12.5f,
					Theme.hint);
			hint.setPadding(0, dp(12), 0, 0);
			card.addView(hint);
		}
	}

	/** A card that states one problem, then offers the one thing that fixes it. */
	private LinearLayout stateCard(int icon, String title, String body, int tone, int container) {
		LinearLayout card = new LinearLayout(this);
		card.setOrientation(LinearLayout.VERTICAL);
		card.setPadding(dp(20), dp(20), dp(20), dp(20));
		card.setBackground(Ui.outlined(this,
				Theme.mix(Theme.surfaceContainerHigh, container,
						Theme.isDark ? 0.26f : 0.34f),
				Theme.withAlpha(tone, 0x3D), 24f, 1f));
		card.setClipToOutline(true);

		LinearLayout head = new LinearLayout(this);
		head.setOrientation(LinearLayout.HORIZONTAL);
		head.setGravity(Gravity.CENTER_VERTICAL);
		head.addView(Ui.iconTile(this, icon, Theme.withAlpha(tone, 0x1F), tone, 42),
				tileParams());

		LinearLayout col = col();
		TextView t = Ui.label(this, title, 17f, Theme.text);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		t.setLetterSpacing(-0.02f);
		col.addView(t);
		TextView d = Ui.label(this, body, 13.5f, Theme.text2);
		d.setLineSpacing(dp(4), 1f);
		d.setPadding(0, dp(5), 0, 0);
		col.addView(d);
		head.addView(col, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		card.addView(head);
		return card;
	}

	private String lastSeenLabel(String iso) {
		if (iso == null || iso.isEmpty() || iso.startsWith("0001-")) {
			return "";
		}
		long then;
		try {
			then = java.time.Instant.parse(iso.replaceAll("\\.[0-9]+Z?$", "Z")).toEpochMilli();
		} catch (Exception e) {
			return "";
		}
		long mins = (System.currentTimeMillis() - then) / 60000L;
		if (mins < 1) {
			return getString(R.string.time_now);
		}
		if (mins < 60) {
			return mins + getString(R.string.time_min);
		}
		long hours = mins / 60;
		if (hours < 24) {
			return hours + getString(R.string.time_hour);
		}
		return (hours / 24) + getString(R.string.time_day);
	}

	private View peerRow(Api.Peer p) {
		LinearLayout row = row();
		final boolean up = p.online && peers.containsKey(p.id);
		final boolean picked = up && chosen.contains(p.id);

		row.addView(Ui.avatar(this, p.name, up));

		Ui.Toggle cb = Ui.toggle(this, picked);
		cb.setEnabled(up);
		cb.setAlpha(up ? 1f : 0.4f);

		LinearLayout col = col();
		col.setPadding(dp(13), 0, dp(6), 0);
		TextView n = Ui.label(this, p.name, 15.5f, (up ? Theme.text : Theme.text2));
		n.setTypeface(null, android.graphics.Typeface.BOLD);
		n.setSingleLine(true);
		n.setEllipsize(android.text.TextUtils.TruncateAt.END);
		col.addView(n);
		TextView meta = new TextView(this);
		String when = up ? "" : lastSeenLabel(p.lastSeen);
		String link;
		if (p.direct) {
			link = getString(R.string.link_direct);
		} else if (!p.relay.isEmpty()) {
			link = getString(R.string.link_relay, p.relay);
		} else {
			link = getString(R.string.link_none);
		}
		meta.setText(p.ip
				+ (p.os.isEmpty() ? "" : "  ·  " + p.os)
				+ (up ? "  ·  " + link
					: "  ·  " + getString(R.string.peer_offline_label)
						+ (when.isEmpty() ? "" : "  ·  " + when)));
		meta.setTextColor(Theme.text2);
		meta.setTextSize(12.5f);
		meta.setMaxLines(2);
		meta.setLineSpacing(dp(2), 1f);
		meta.setIncludeFontPadding(false);
		meta.setPadding(0, dp(4), 0, 0);
		col.addView(meta);
		row.addView(col, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		slp.leftMargin = dp(4);
		row.addView(cb, slp);

		View send = iconButton(R.drawable.ic_send, up ? Theme.accent : Theme.hint,
				R.string.send, v -> launchPicker(java.util.Collections.singletonList(p.id)));
		send.setEnabled(up);
		send.setAlpha(up ? 1f : 0.35f);
		LinearLayout.LayoutParams sendLp = new LinearLayout.LayoutParams(dp(44), dp(44));
		sendLp.leftMargin = dp(2);
		row.addView(send, sendLp);

		OnToggle peer = () -> {
			if (!up) {
				toast(getString(R.string.peer_offline_toast));
				return;
			}
			boolean now = !chosen.contains(p.id);
			if (now) {
				chosen.add(p.id);
			} else {
				chosen.remove(p.id);
			}
			// Reflect the choice in place. Rebuilding the whole screen to
			// show a tick used to cost a root round-trip and reset the
			// scroll position for a switch that had already moved.
			cb.setChecked(now);
			paintPeerRow(row, now);
			saveTargets();
			updateSendButton();
		};
		row.setOnClickListener(v -> peer.run());
		row.setClickable(true);
		paintPeerRow(row, picked);
		Ui.pressable(row);
		cb.setOnCheckedChangeListener(on -> peer.run());
		return row;
	}

	/** The row itself carries the selection, not just the switch on its end. */
	private void paintPeerRow(View row, boolean picked) {
		if (picked) {
			row.setBackground(Ui.ripple(this,
					Ui.rounded(this, Theme.withAlpha(Theme.secondaryContainer,
							Theme.isDark ? 0x66 : 0x99), 24f),
					Theme.withAlpha(Theme.onSurface, 0x1F), null));
		} else {
			row.setBackground(Ui.press(this, 24f));
		}
	}

	private View iconButton(int drawable, int color, int label, View.OnClickListener l) {
		ImageView v = new ImageView(this);
		v.setImageResource(drawable);
		v.setColorFilter(color);
		v.setContentDescription(getString(label));
		v.setPadding(dp(12), dp(12), dp(12), dp(12));
		v.setClickable(true);
		v.setFocusable(true);
		v.setBackground(Ui.press(this, 999f));
		v.setOnClickListener(l);
		return v;
	}

	private interface OnToggle {
		void run();
	}

	private void copy(String ip) {
		android.content.ClipboardManager cm = (android.content.ClipboardManager)
				getSystemService(CLIPBOARD_SERVICE);
		if (cm != null) {
			cm.setPrimaryClip(android.content.ClipData.newPlainText("tailscale", ip));
			toast(getString(R.string.copied, ip));
		}
	}

	private EditText clipInput;
	private boolean clipSending;

	private void addClipboard(LinearLayout panel) {
		TextView heading = Ui.label(this, getString(R.string.clip_text), 13f, Theme.text2);
		heading.setTypeface(null, android.graphics.Typeface.BOLD);
		heading.setPadding(dp(3), dp(10), 0, dp(7));
		panel.addView(heading);
		if (clipInput == null) {
			clipInput = new EditText(this);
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
		clipInput.setBackground(Ui.fieldBg(this));
		panel.addView(clipInput);
		LinearLayout buttons = new LinearLayout(this);
		TextView paste = Ui.tonal(this, getString(R.string.clip_paste));
		paste.setOnClickListener(v -> pasteClipboard());
		TextView send = Ui.tonal(this, getString(R.string.clip_send));
		send.setBackground(Ui.primaryButton(this, true));
		send.setTextColor(Theme.onPrimary);
		send.setOnClickListener(v -> sendClipboard());
		buttons.setBaselineAligned(false);
		for (View button : new View[]{paste, send}) {
			button.setMinimumHeight(dp(48));
			LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
			lp.setMargins(dp(3), dp(10), dp(3), 0);
			buttons.addView(button, lp);
		}
		panel.addView(buttons);
	}

	private void pasteClipboard() {
		try {
			android.content.ClipboardManager manager = getSystemService(android.content.ClipboardManager.class);
			android.content.ClipData data = manager.getPrimaryClip();
			CharSequence value = data == null || data.getItemCount() == 0 ? null : data.getItemAt(0).getText();
			if (value != null && value.length() > 0) {
				String text = value.toString();
				if (text.indexOf(0) >= 0 || text.getBytes(java.nio.charset.StandardCharsets.UTF_8).length > ClipSubmit.LIMIT) {
					toast(getString(R.string.clip_size));
					return;
				}
				clipInput.setText(text);
				clipInput.setSelection(text.length());
				return;
			}
		} catch (SecurityException ignored) { }
		toast(getString(R.string.clip_empty));
	}

	private void sendClipboard() {
		if (clipSending) return;
		List<String> targets = currentTargets();
		if (targets.isEmpty()) { toast(getString(R.string.pick_a_device)); return; }
		for (String id : targets) {
			if (!"windows".equalsIgnoreCase(peers.get(id).os)) {
				toast(getString(R.string.clip_choose));
				return;
			}
		}
		String text = clipInput.getText().toString();
		if (text.isEmpty() || text.indexOf(0) >= 0
				|| text.getBytes(java.nio.charset.StandardCharsets.UTF_8).length > ClipSubmit.LIMIT) {
			toast(getString(R.string.clip_size));
			return;
		}
		if (targets.size() > ClipSubmit.MAX_TARGETS) {
			toast(getString(R.string.clip_too_many));
			return;
		}
		clipSending = true;
		new Thread(() -> {
			String id;
			try {
				id = ClipSubmit.enqueue(targets, text);
			} catch (Exception error) {
				ui.post(() -> {
					clipSending = false;
					toast(getString(error instanceof ClipSubmit.Busy ? R.string.clip_busy : R.string.clip_failed));
				});
				return;
			}
			ui.post(() -> {
				clipSending = false;
				toast(getString(R.string.clip_queued));
			});
			pollClipboard(id, text, targets.size(), android.os.SystemClock.elapsedRealtime() + 360_000);
		}, "tailbridge-clip-submit").start();
	}

	private void pollClipboard(String id, String text, int total, long until) {
		ui.postDelayed(() -> {
			if (isFinishing() || isDestroyed() || android.os.SystemClock.elapsedRealtime() >= until) return;
			new Thread(() -> {
				try {
					String status = ClipSubmit.status(id);
					if ("pending".equals(status)) {
						pollClipboard(id, text, total, until);
						return;
					}
					int sent = status.startsWith("done ") ? Integer.parseInt(status.substring(5)) : 0;
					ui.post(() -> {
						if (isFinishing() || isDestroyed()) return;
						if (sent == total && text.contentEquals(clipInput.getText())) clipInput.setText("");
						toast(sent == 0 ? getString(R.string.clip_failed)
								: getString(R.string.clip_result, sent, total));
					});
				} catch (Exception unavailable) {
					pollClipboard(id, text, total, until);
				}
			}, "tailbridge-clip-status").start();
		}, 2000);
	}

	private void onSendPressed() {
		List<String> to = currentTargets();
		if (to.isEmpty()) {
			toast(getString(R.string.pick_a_device));
			return;
		}
		if (!pendingUris.isEmpty()) {
			dispatch(new ArrayList<>(pendingUris), to);
			pendingUris.clear();
			return;
		}
		launchPicker(to);
	}

	private void saveTargets() {
		StringBuilder b = new StringBuilder();
		for (String n : chosen) {
			if (b.length() > 0) {
				b.append(',');
			}
			b.append(n);
		}
		defaultTargets = b.toString();
		getPreferences(0).edit().putString("targetNodeIds", defaultTargets).apply();
	}

	private List<String> currentTargets() {
		return new ArrayList<>(chosen);
	}

	private void updateSendButton() {
		if (sendBtn == null) {
			return;
		}
		chosen.retainAll(onlinePeers);
		int n = chosen.size();
		boolean on = signedIn(status) && n > 0;
		boolean hasFiles = !pendingUris.isEmpty();
		sendBtn.setEnabled(on);
		int foreground = on ? (hasFiles ? Theme.onPrimary : Theme.onSecondaryContainer)
				: Theme.onSurfaceVariant;
		sendBtn.setTextColor(foreground);
		sendBtn.setBackground(hasFiles ? Ui.primaryButton(this, on) : Ui.tonalButton(this));
		android.graphics.drawable.Drawable action = getResources().getDrawable(
				hasFiles ? R.drawable.ic_send : R.drawable.ic_folder, getTheme()).mutate();
		action.setBounds(0, 0, dp(19), dp(19));
		action.setTint(foreground);
		sendBtn.setCompoundDrawables(action, null, null, null);
		if (hasFiles && n == 1) {
			sendBtn.setText(getString(R.string.send_to, peers.get(chosen.iterator().next()).name));
		} else if (hasFiles && n > 1) {
			sendBtn.setText(getString(R.string.send_to_n, n));
		} else if (!signedIn(status)) {
			sendBtn.setText(getString(R.string.send_need_signin));
		} else if (onlinePeers.isEmpty()) {
			sendBtn.setText(getString(R.string.send_no_online));
		} else if (n == 0) {
			sendBtn.setText(getString(R.string.pick_a_device));
		} else {
			sendBtn.setText(getString(R.string.send_files));
		}
	}

	private void launchPicker(List<String> ids) {
		if (ids.isEmpty()) {
			toast(getString(R.string.pick_a_device));
			return;
		}
		lastPick.clear();
		lastPick.addAll(ids);
		Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
		i.addCategory(Intent.CATEGORY_OPENABLE);
		i.setType("*/*");
		i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
		try {
			startActivityForResult(i, REQ_PICK);
		} catch (Exception e) {
			toast(getString(R.string.no_picker));
		}
	}

	@Override
	protected void onActivityResult(int req, int result, Intent data) {
		super.onActivityResult(req, result, data);
		if (req == REQ_TREE) {
			if (result == RESULT_OK && data != null && data.getData() != null) {
				adoptReceiveTree(data.getData());
			}
			return;
		}
		if (req != REQ_PICK || result != RESULT_OK || data == null) {
			return;
		}
		final List<Uri> uris = new ArrayList<>();
		if (data.getClipData() != null) {
			for (int i = 0; i < data.getClipData().getItemCount(); i++) {
				uris.add(data.getClipData().getItemAt(i).getUri());
			}
		} else if (data.getData() != null) {
			uris.add(data.getData());
		}
		if (uris.isEmpty() || lastPick.isEmpty()) {
			Log.w(TAG, "picker result dropped: " + uris.size() + " uri(s), "
					+ lastPick.size() + " target(s)");
			if (uris.isEmpty()) {
				toast(getString(R.string.nothing_picked));
			}
			return;
		}
		dispatch(uris, new ArrayList<>(lastPick));
		lastPick.clear();
	}

	private void dispatch(List<Uri> uris, List<String> to) {
		final List<String> targets = new ArrayList<>();
		for (String p : to) {
			if (p != null && !p.isEmpty() && !targets.contains(p)) {
				targets.add(p);
			}
		}
		if (targets.isEmpty()) {
			toast(getString(R.string.pick_a_device));
			return;
		}

		final TransferDialog progress = new TransferDialog(this,
				getString(R.string.send_progress_staging));

		new Thread(() -> {
			try {
				java.io.File dir = new java.io.File(getCacheDir(), "send");
				List<java.io.File> files = new ArrayList<>();
				int failed = 0;
				for (Uri u : uris) {
					try {
						files.add(Stage.copy(this, u, dir));
					} catch (Exception e) {
						failed++;
						Log.w(TAG, "could not stage " + u + ": " + e);
					}
				}

				if (files.isEmpty()) {
					ui.post(() -> progress.failure(
							getString(R.string.send_fail_title),
							getString(R.string.send_no_files), null, null));
					return;
				}

				final int total = targets.size() * files.size();
				int done = 0;
				int ok = 0;
				StringBuilder problems = new StringBuilder();

				for (String id : targets) {
					Api.Peer peer;
					try {
						peer = Api.resolve(Api.status(), id);
					} catch (Exception unavailable) {
						failed += files.size();
						done += files.size();
						problems.append(errorText(unavailable)).append('\n');
						continue;
					}
					final String label = peer.name;
					for (java.io.File f : files) {
						final int n = ++done;
						ui.post(() -> progress.subtitle(getString(
								R.string.send_progress_current, n, total,
								f.getName(), label)));
						try {
							Api.send(peer.ip, f.getAbsolutePath());
							ok++;
						} catch (Root.Denied e) {
							failed++;
							problems.append(label).append(": ")
									.append(getString(R.string.need_root_short)).append('\n');
						} catch (Exception e) {
							failed++;
							if (problems.length() < 320) {
								problems.append(label).append(": ")
										.append(errorText(e)).append('\n');
							}
						}
					}
				}

				final int fOk = ok, fFailed = failed, fTotal = total;
				final String p = problems.toString().trim();

				// The copies were only ever a hand-off between the picker and
				// the daemon. Leaving them behind filled the cache a little
				// more with every send.
				for (java.io.File f : files) {
					//noinspection ResultOfMethodCallIgnored
					f.delete();
				}
				// Text shared into the app is staged as a file:// in
				// cache/share. It is spent once the send is done.
				for (Uri u : uris) {
					if ("file".equals(u.getScheme()) && u.getPath() != null) {
						//noinspection ResultOfMethodCallIgnored
						new java.io.File(u.getPath()).delete();
					}
				}

				ui.post(() -> {
					if (fFailed == 0) {
						progress.success(getString(R.string.sent_summary,
								fOk, targets.size()));
					} else {
						progress.failure(getString(R.string.send_fail_title),
								getString(R.string.send_fail_sub, fOk, fTotal),
								p, null);
					}
					refresh();
				});
			} catch (Throwable t) {
				Log.w(TAG, "send run failed", t);
				ui.post(() -> progress.failure(
						getString(R.string.send_fail_title),
						errorText(t), null, null));
			}
		}).start();
	}

	private void buildSettings(JSONObject st) {
		pSettings.removeAllViews();
		switches.clear();
		Map<String, Boolean> flags = Api.flagsFrom(st);
		boolean online = daemonUp(st);

		LinearLayout c1 = group(pSettings, getString(R.string.connectivity));
		action(c1, R.drawable.ic_globe, getString(R.string.dns_open_console),
				getString(R.string.dns_console_row_sub), v -> open(DNS_CONSOLE_URL));
		addToggle(c1, R.drawable.ic_route, "accept-routes", getString(R.string.t_accept_routes),
				getString(R.string.t_accept_routes_sub), flags, online);
		addToggle(c1, R.drawable.ic_shield, "shields-up", getString(R.string.t_shields_up),
				getString(R.string.t_shields_up_sub), flags, online);

		LinearLayout c2 = group(pSettings, getString(R.string.services));
		addToggle(c2, R.drawable.ic_terminal, "run-ssh", getString(R.string.t_ssh),
				getString(R.string.t_ssh_sub), flags, online);
		addToggle(c2, R.drawable.ic_globe, "run-webclient", getString(R.string.t_webclient),
				getString(R.string.t_webclient_sub), flags, online);

		// Appearance sits last on purpose: it is the group someone goes
		// looking for once, not the one they came to this tab for.
		LinearLayout ap = group(pSettings, getString(R.string.appearance));
		TextView themeSub = Ui.label(this, themeModeSub(), 12.5f, Theme.text2);
		themeSub.setId(R.id.rowSub);
		ap.addView(themeRow(themeSub));
		ap.addView(themeSegment());
		line(ap);
		Ui.Toggle dyn = addSwitch(ap, R.drawable.ic_spark,
				getString(R.string.dynamic_color),
				android.os.Build.VERSION.SDK_INT >= 31
						? getString(R.string.dynamic_color_sub)
						: getString(R.string.dynamic_color_unavailable),
				Theme.dynamic(this), on -> {
					Theme.setDynamic(this, on);
					recreate();
				});
		boolean canDynamic = android.os.Build.VERSION.SDK_INT >= 31;
		setRowEnabled(dyn, canDynamic);

		boolean dark = Theme.darkNow(this);
		Ui.Toggle black = addSwitch(ap, R.drawable.ic_moon, getString(R.string.amoled),
				dark ? getString(R.string.amoled_sub) : getString(R.string.amoled_needs_dark),
				dark && Theme.amoled(this), on -> {
					Theme.setAmoled(this, on);
					recreate();
				});
		setRowEnabled(black, dark);

		if (!online) {
			note(pSettings, getString(R.string.daemon_stopped_note));
		}
		note(pSettings, getString(R.string.footnote));
	}

	/** The label half of the Theme row; the segment control sits underneath. */
	private View themeRow(TextView sub) {
		LinearLayout row = row();
		row.addView(Ui.iconTile(this, R.drawable.ic_palette,
				Theme.accentDim, Theme.accent, 40), tileParams());

		LinearLayout col = col();
		TextView t = Ui.label(this, getString(R.string.theme_mode), 15.5f, Theme.text);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		col.addView(t);
		sub.setPadding(0, dp(3), 0, 0);
		col.addView(sub);
		row.addView(col, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		return row;
	}

	/** Three choices, all visible, one already filled: no popup needed. */
	private View themeSegment() {
		LinearLayout seg = new LinearLayout(this);
		seg.setOrientation(LinearLayout.HORIZONTAL);
		// The track and the moving segment must describe the same shape. A
		// 16dp rounded field holding a fully round pill left four visible
		// corners that did not line up, which is what made the control look
		// assembled rather than drawn.
		seg.setBackground(Ui.outlined(this, Theme.field, Theme.hairline, 999f, 1f));
		LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
		slp.leftMargin = dp(18);
		slp.rightMargin = dp(18);
		slp.bottomMargin = dp(16);
		seg.setLayoutParams(slp);
		seg.setPadding(dp(4), dp(4), dp(4), dp(4));

		int now = Theme.mode(this);
		int[] modes = { Theme.MODE_SYSTEM, Theme.MODE_LIGHT, Theme.MODE_DARK };
		int[] labels = { R.string.theme_system, R.string.theme_light, R.string.theme_dark };
		for (int i = 0; i < modes.length; i++) {
			final int mode = modes[i];
			boolean on = mode == now;
			TextView b = Ui.label(this, getString(labels[i]), 13f,
					on ? Theme.onSecondaryContainer : Theme.text2);
			b.setTypeface(null, on ? android.graphics.Typeface.BOLD
					: android.graphics.Typeface.NORMAL);
			b.setGravity(Gravity.CENTER);
			b.setMaxLines(1);
			b.setAutoSizeTextTypeUniformWithConfiguration(10, 13, 1, android.util.TypedValue.COMPLEX_UNIT_SP);
			b.setBackground(on
					? Ui.ripple(this, Ui.rounded(this, Theme.secondaryContainer, 999f),
							Theme.withAlpha(Theme.onSecondaryContainer, 0x33), null)
					: Ui.press(this, 999f));
			b.setClickable(true);
			b.setFocusable(true);
			b.setOnClickListener(v -> {
				if (Theme.mode(this) != mode) {
					Theme.setMode(this, mode);
					recreate();
				}
			});
			LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(40), 1f);
			seg.addView(b, lp);
		}
		return seg;
	}

	private String themeModeSub() {
		switch (Theme.mode(this)) {
			case Theme.MODE_LIGHT:
				return getString(R.string.theme_light_sub);
			case Theme.MODE_DARK:
				return getString(R.string.theme_dark_sub);
			default:
				return getString(R.string.theme_system_sub);
		}
	}

	private Ui.Toggle addToggle(LinearLayout g, int icon, String key, String label,
			String desc, Map<String, Boolean> flags, boolean online) {
		Ui.Toggle sw = addSwitch(g, icon, label,
				online ? desc : desc + "  ·  " + getString(R.string.needs_daemon),
				flags.getOrDefault(key, false),
				checked -> applyPref(key, String.valueOf(checked), label));
		setRowEnabled(sw, online);
		switches.put(key, sw);
		return sw;
	}

	/** Dim the whole row, not just the 52dp switch, when a control is unavailable. */
	private void setRowEnabled(Ui.Toggle sw, boolean on) {
		sw.setEnabled(on);
		View row = sw.getParent() instanceof View ? (View) sw.getParent() : null;
		if (row != null) {
			row.setEnabled(on);
			row.setAlpha(on ? 1f : 0.52f);
		}
	}

	private void applyPref(String key, String value, String label) {
		new Thread(() -> {
			try {
				final JSONObject st = Api.set(key, value);
				ui.post(() -> {
					if ("hostname".equals(key)) {
						toast(getString(R.string.hostname_saved));
					} else if ("advertise-routes".equals(key)) {
						toast(getString(R.string.routes_saved));
					} else {
						toast(getString(isTrue(value) ? R.string.turned_on
								: R.string.turned_off, label));
					}
					status = st;
					dirty[TAB_SETTINGS] = true;
					buildVisible();
				});
			} catch (Root.Denied e) {
				ui.post(() -> toast(getString(R.string.need_root_short)));
			} catch (Exception e) {
				ui.post(() -> {
					toast(getString(R.string.failed, errorText(e)));
					// Rebuild from the last state the daemon confirmed. The
					// old path detached the listener and flipped the switch by
					// hand, which left that row dead for the rest of the
					// session.
					if (status != null) {
						dirty[TAB_SETTINGS] = true;
						buildVisible();
					}
				});
			}
		}).start();
	}

	private static boolean isTrue(String v) {
		return "true".equals(v);
	}

	private String backendLabel(String state) {
		switch (state) {
			case "Starting": return getString(R.string.backend_start);
			case "NeedsLogin": return getString(R.string.backend_login);
			case "NeedsMachineAuth": return getString(R.string.backend_auth);
			case "Running": return getString(R.string.backend_run);
			case "Stopped": return getString(R.string.backend_stop);
			case "NoState": return getString(R.string.backend_none);
			case "InUseOtherUser": return getString(R.string.backend_use);
			default: return state;
		}
	}

	// Keep raw daemon and server diagnostics in the underlying exceptions, outside the translated UI.
	private String errorText(Throwable e) {
		String m = e.getMessage();
		int id = 0;
		if (e instanceof Root.Denied) id = R.string.err_root;
		else if (e instanceof Root.Timeout || e instanceof Api.Slow) id = R.string.err_timeout;
		else if (e instanceof Api.ApiBroken) id = R.string.module_broken_short;
		else if (m == null || m.isEmpty() || m.equals("unknown error")) id = R.string.unknown_error;
		else if (m.startsWith("rate limited by GitHub")) id = R.string.err_limit;
		else if (m.startsWith("no auth URL")) id = R.string.no_login_url;
		else if (m.startsWith("set: invalid hostname")) id = R.string.err_name;
		else if (m.startsWith("set: invalid routes")) id = R.string.routes_invalid;
		else if (m.startsWith("invalid peer:")) id = R.string.err_peer;
		else if (m.startsWith("send: no such file:")) id = R.string.err_file;
		else if (m.equals("logout failed")) id = R.string.err_logout;
		else if (m.startsWith("the updater did not report")) id = R.string.err_update;
		if (id == 0) return m;
		return getString(id);
	}

	private void buildSystem(JSONObject st) {
		pSystem.removeAllViews();
		updateRow = null;
		updateTitle = null;
		updateSub = null;

		systemHero(st);

		// The daemon lives with the rest of the system controls. It used to
		// be repeated on the Send screen as well, which put two Start/Stop
		// switches in front of the one thing Send is for.
		LinearLayout d = group(pSystem, getString(R.string.daemon));
		addSwitch(d, R.drawable.ic_power, getString(R.string.service),
				getString(R.string.service_sub), daemonUp(st),
				on -> service(on ? "start" : "stop"));
		action(d, R.drawable.ic_refresh, getString(R.string.restart), null,
				v -> service("restart"));
		View supRow = action(d, R.drawable.ic_heart, getString(R.string.supervisor),
				supervisorUp(st) ? getString(R.string.supervisor_running)
						: getString(R.string.supervisor_stopped), null);
		supervisorSub = supRow.findViewById(R.id.rowSub);
		action(d, R.drawable.ic_globe, getString(R.string.console), null,
				v -> open(CONSOLE_URL));

		JSONObject tn = st.optJSONObject("tailnet");
		String account = tn == null ? "" : tn.optString("name", "");

		// How many Taildrop files landed while the app was closed. One
		// question per launch; the answer repaints this tab once.
		if (!receivedChecked) {
			receivedChecked = true;
			new Thread(() -> {
				try {
					JSONObject got = Api.received();
					final int n = got.optInt("count", 0);
					receivedCount = n;
					if (n > 0) {
						ui.post(() -> {
							dirty[TAB_SYSTEM] = true;
							buildVisible();
						});
					}
				} catch (Exception e) {
					// Try again on the next visit rather than remembering a
					// failure as an answer of zero.
					receivedChecked = false;
				}
			}).start();
		}

		LinearLayout a1 = group(pSystem, getString(R.string.account));
		value(a1, R.drawable.ic_person, getString(R.string.tailnet), account.isEmpty()
				? getString(R.string.not_signed_in) : account);
		if (account.isEmpty()) {
			action(a1, R.drawable.ic_logout, getString(R.string.sign_in), null,
					v -> doLogin());
		} else {
			action(a1, R.drawable.ic_logout, getString(R.string.sign_out), null,
					v -> confirmSignOut());
		}

		LinearLayout u = group(pSystem, getString(R.string.software));
		value(u, R.drawable.ic_terminal, getString(R.string.tailscaled_version), st.optString("version", "—"));
		value(u, R.drawable.ic_settings, getString(R.string.module_version), st.optString("module", "—"));
		updateRow = action(u, R.drawable.ic_download, getString(R.string.check_updates),
				getString(R.string.update_check_hint), v -> updateNow());
		updateTitle = updateRow.findViewById(R.id.rowTitle);
		updateSub = updateRow.findViewById(R.id.rowSub);
		paintUpdateRow();
		action(u, R.drawable.ic_history, getString(R.string.rollback), null, v -> rollback());

		// Taildrop gets its own group: the receive folder is a real setting,
		// not a footnote under software updates. Everything here is about
		// where arriving files go and how to get to them.
		LinearLayout td = group(pSystem, getString(R.string.taildrop_group));
		action(td, R.drawable.ic_folder, getString(R.string.receive_folder),
				getString(R.string.receive_folder_sub, Store.receiveLabel(this)),
				v -> showReceiveFolderSheet());
		line(td);
		action(td, R.drawable.ic_send, getString(R.string.receive_open),
				receivedCount > 0
						? getString(R.string.received_files_row, receivedCount)
						: getString(R.string.taildrop_folder_sub),
				v -> openTaildropFolder());

		buildWirelessAdb(st);

		LinearLayout a = group(pSystem, getString(R.string.about));
		action(a, R.drawable.ic_list, getString(R.string.logs),
				getString(R.string.logs_sub), v -> showLogs());
		line(a);
		action(a, R.drawable.ic_globe, getString(R.string.github_link), null,
				v -> open(GITHUB_URL));
		note(pSystem, getString(R.string.credits_body));
	}

	/**
	 * Wireless debugging, with the warning treated like one.
	 *
	 * <p>The old version ended the card in a single small grey paragraph,
	 * which is exactly what a warning should never be: the least visible
	 * text on the page describing the most dangerous switch on it. Now the
	 * port, the command and the risk are three full-size blocks.
	 */
	private void buildWirelessAdb(JSONObject st) {
		LinearLayout w = group(pSystem, getString(R.string.wireless_adb_group));
		addSwitch(w, R.drawable.ic_wifi, getString(R.string.wireless_adb_switch),
				getString(R.string.wireless_adb_sub), adbWireless,
				on -> confirmWirelessAdb(on));

		String ip = tsIpv4(st);
		if (adbWireless && !ip.isEmpty()) {
			w.addView(adbPanel(ip), insetBlockParams());
		} else if (!adbWireless) {
			w.addView(adbOffNote(), insetBlockParams());
		}
	}

	private LinearLayout.LayoutParams insetBlockParams() {
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.leftMargin = dp(18);
		lp.rightMargin = dp(18);
		lp.bottomMargin = dp(18);
		return lp;
	}

	private View adbOffNote() {
		LinearLayout box = new LinearLayout(this);
		box.setOrientation(LinearLayout.HORIZONTAL);
		box.setGravity(Gravity.CENTER_VERTICAL);
		box.setPadding(dp(16), dp(15), dp(16), dp(15));
		box.setBackground(Ui.outlined(this, Theme.surfaceContainerHigh,
				Theme.hairline, 18f, 1f));
		box.setClipToOutline(true);

		box.addView(Ui.iconTile(this, R.drawable.ic_shield,
				Theme.withAlpha(Theme.success, 0x1F), Theme.success, 40), tileParams());

		LinearLayout col = col();
		TextView t = Ui.label(this, getString(R.string.adb_off_title), 14.5f, Theme.text);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		col.addView(t);
		TextView b = Ui.label(this, getString(R.string.adb_off_body), 12.5f, Theme.text2);
		b.setLineSpacing(dp(3), 1f);
		b.setPadding(0, dp(3), 0, 0);
		col.addView(b);
		box.addView(col, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		return box;
	}

	private View adbPanel(String ip) {
		final String address = ip + ":5555";
		final String command = "adb connect " + address;

		LinearLayout box = new LinearLayout(this);
		box.setOrientation(LinearLayout.VERTICAL);
		box.setPadding(dp(16), dp(16), dp(16), dp(16));
		box.setBackground(Ui.outlined(this,
				Theme.mix(Theme.surfaceContainerHigh, Theme.errorContainer,
						Theme.isDark ? 0.30f : 0.22f),
				Theme.withAlpha(Theme.error, 0x40), 18f, 1f));
		box.setClipToOutline(true);

		LinearLayout head = new LinearLayout(this);
		head.setOrientation(LinearLayout.HORIZONTAL);
		head.setGravity(Gravity.CENTER_VERTICAL);
		head.addView(Ui.iconTile(this, R.drawable.ic_warn,
				Theme.withAlpha(Theme.error, 0x1F), Theme.error, 42), tileParams());

		LinearLayout hc = col();
		TextView t = Ui.label(this, getString(R.string.adb_risk_title), 15.5f, Theme.error);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		hc.addView(t);
		TextView b = Ui.label(this, getString(R.string.adb_risk_body), 13f, Theme.text2);
		b.setLineSpacing(dp(4), 1f);
		b.setPadding(0, dp(4), 0, 0);
		hc.addView(b);
		head.addView(hc, new LinearLayout.LayoutParams(0,
				ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		box.addView(head);

		// The address and the exact command: what you need, at a size you
		// can read while holding the phone at arm's length. The old panel
		// set the command at 12.5sp, which is caption size for the one
		// string this whole switch exists to give you. The copy action moved
		// up beside the step label so the value gets the full plate width
		// instead of being squeezed by a button on its right.
		box.addView(adbStepHead(getString(R.string.adb_address_eyebrow), address,
				R.string.wireless_adb_copy), blockGap(18));

		LinearLayout addrRow = new LinearLayout(this);
		addrRow.setOrientation(LinearLayout.HORIZONTAL);
		addrRow.setGravity(Gravity.CENTER_VERTICAL);
		addrRow.setPadding(dp(16), dp(10), dp(16), dp(10));
		addrRow.setBackground(Ui.fieldBg(this));

		TextView addr = Ui.label(this, address, 21f, Theme.text);
		addr.setTypeface(android.graphics.Typeface.MONOSPACE,
				android.graphics.Typeface.BOLD);
		addr.setLetterSpacing(0.01f);
		addr.setSingleLine(true);
		addr.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
		addrRow.addView(addr, new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
		box.addView(addrRow, blockGap(5));

		box.addView(adbStepHead(getString(R.string.adb_command_eyebrow), command,
				R.string.wireless_adb_copy_command), blockGap(18));

		LinearLayout cmdRow = new LinearLayout(this);
		cmdRow.setOrientation(LinearLayout.HORIZONTAL);
		cmdRow.setGravity(Gravity.CENTER_VERTICAL);
		cmdRow.setPadding(dp(16), dp(10), dp(16), dp(10));
		cmdRow.setBackground(Ui.fieldBg(this));

		TextView cmd = Ui.label(this, command, 16f, Theme.text);
		cmd.setTypeface(android.graphics.Typeface.MONOSPACE,
				android.graphics.Typeface.BOLD);
		cmd.setSingleLine(true);
		cmd.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
		cmdRow.addView(cmd, new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
		box.addView(cmdRow, blockGap(5));

		TextView done = Ui.label(this, getString(R.string.adb_turn_off_hint),
				12f, Theme.hint);
		done.setPadding(0, dp(10), 0, 0);
		box.addView(done);
		return box;
	}

	private View adbStepHead(String label, final String value, int copyLabel) {
		LinearLayout head = new LinearLayout(this);
		head.setOrientation(LinearLayout.HORIZONTAL);
		head.setGravity(Gravity.CENTER_VERTICAL);
		head.addView(Ui.eyebrow(this, label), new LinearLayout.LayoutParams(
				0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		View cp = iconButton(R.drawable.ic_copy, Theme.accent, copyLabel,
				v -> copy(value));
		head.addView(cp, new LinearLayout.LayoutParams(dp(36), dp(36)));
		return head;
	}

	private LinearLayout.LayoutParams blockGap(int topDp) {
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.topMargin = dp(topDp);
		return lp;
	}

	private void paintUpdateRow() {
		if (updateRow == null || updateTitle == null) {
			return;
		}
		boolean has = !latestVersion.isEmpty();
		updateTitle.setText(has ? getString(R.string.install_update, latestVersion)
				: getString(R.string.check_updates));
		if (updateSub != null) {
			updateSub.setText(has
					? getString(R.string.update_available, latestVersion)
					: getString(R.string.update_check_hint));
		}
	}

	private void service(String action) {
		toast(getString(R.string.working));
		new Thread(() -> {
			try {
				final JSONObject st = Api.service(action);
				ui.post(() -> {
					toast(getString(R.string.done));
					status = st;
					latestVersion = "";
					render(st);
				});
			} catch (Exception e) {
				ui.post(() -> {
					toast(getString(R.string.failed, errorText(e)));
					refresh();
				});
			}
		}).start();
	}

	private void updateNow() {
		toast(getString(R.string.checking));
		new Thread(() -> {
			try {
				final JSONObject info = Api.updateCheckInfo();
				final String cur = info.optString("current", "");
				final String latest = info.optString("latest", "");
				final boolean available = info.optBoolean("available", false)
						&& !latest.isEmpty() && !latest.equals(cur);

				if (!available) {
					final boolean knowLatest = !latest.isEmpty() && !latest.equals(cur);
					ui.post(() -> {
						latestVersion = "";
						paintUpdateRow();
						toast(knowLatest
								? getString(R.string.up_to_date, cur.isEmpty() ? latest : cur)
								: getString(R.string.update_unchanged,
										cur.isEmpty() ? "?" : cur));
						refresh();
					});
					return;
				}

				ui.post(() -> toast(getString(R.string.installing_update, latest)));
				final JSONObject res = Api.update();
				final boolean moved = res.optBoolean("updated", false);
				final String after = res.optString("after", cur);
				ui.post(() -> {
					latestVersion = "";
					toast(moved
							? getString(R.string.update_done, cur, after)
							: getString(R.string.update_unchanged, after));
					refresh();
				});
			} catch (Exception e) {
				ui.post(() -> toast(getString(R.string.failed, errorText(e))));
			}
		}).start();
	}

	private void rollback() {
		Sheet.confirm(this, getString(R.string.rollback),
				getString(R.string.rollback_confirm),
				getString(R.string.rollback), true, () -> {
					new Thread(() -> {
						try {
							ui.post(() -> toast(getString(R.string.done)));
							Api.rollback();
							ui.post(() -> refresh());
						} catch (Exception e) {
							ui.post(() -> toast(getString(R.string.failed,
									errorText(e))));
						}
					}).start();
				});
	}

	private void showLogs() {
		new Thread(() -> {
			try {
				final String log = Api.logs(400);
				ui.post(() -> logDialog(log));
			} catch (Exception e) {
				ui.post(() -> toast(getString(R.string.failed, errorText(e))));
			}
		}).start();
	}

	private void logDialog(String log) {
		final String[] lines = log.split("\n");
		final boolean[] problemsOnly = {false};

		final Sheet sheet = Sheet.card(this).title(getString(R.string.logs));

		final TextView filter = chip(getString(R.string.filter_problems));
		TextView reload = chip(getString(R.string.refresh));
		LinearLayout chips = new LinearLayout(this);
		chips.setOrientation(LinearLayout.HORIZONTAL);
		chips.setGravity(Gravity.CENTER_VERTICAL);
		chips.addView(filter);
		View gap = new View(this);
		chips.addView(gap, new LinearLayout.LayoutParams(0, 1, 1f));
		chips.addView(reload);
		sheet.add(chips);

		final ScrollView scroll = new ScrollView(this);
		scroll.setHorizontalScrollBarEnabled(false);
		scroll.setVerticalScrollBarEnabled(false);
		final TextView body = new TextView(this);
		body.setTextSize(11);
		body.setTextColor(Theme.text2);
		body.setTypeface(android.graphics.Typeface.MONOSPACE);
		body.setLineSpacing(dp(3), 1f);
		body.setPadding(dp(14), dp(12), dp(14), dp(12));
		body.setBackground(Ui.fieldBg(this));
		scroll.addView(body, new ViewGroup.LayoutParams(
				ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
		sheet.add(scroll, 380);

		Runnable paint = () -> {
			body.setText(paintLog(lines, problemsOnly[0]));
			int shown = problemsOnly[0] ? countProblems(lines) : lines.length;
			sheet.subtitle(getString(R.string.log_lines, shown));
			filter.setText(problemsOnly[0] ? R.string.filter_all : R.string.filter_problems);
			scroll.post(() -> scroll.fullScroll(View.FOCUS_UP));
		};

		filter.setOnClickListener(v -> {
			problemsOnly[0] = !problemsOnly[0];
			paint.run();
		});
		reload.setOnClickListener(v -> {
			sheet.dismiss();
			showLogs();
		});
		sheet.primary(getString(R.string.copy), () -> {
			android.content.ClipboardManager cm =
					(android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
			if (cm != null) {
				cm.setPrimaryClip(android.content.ClipData.newPlainText("tailscale",
						String.join("\n", lines)));
				toast(getString(R.string.log_copied));
			}
		});
		sheet.secondary(getString(R.string.close));

		paint.run();
		sheet.show();
	}

	private TextView chip(CharSequence label) {
		TextView b = Ui.label(this, label, 13f, Theme.onSecondaryContainer);
		b.setTypeface(null, android.graphics.Typeface.BOLD);
		b.setGravity(Gravity.CENTER);
		b.setMinHeight(dp(38));
		b.setPadding(dp(16), dp(9), dp(16), dp(9));
		b.setBackground(Ui.ripple(this,
				Ui.rounded(this, Theme.secondaryContainer, 999f),
				Theme.withAlpha(Theme.onSecondaryContainer, 0x33), null));
		b.setClickable(true);
		b.setFocusable(true);
		Ui.pressable(b);
		return b;
	}

	private CharSequence paintLog(String[] lines, boolean problemsOnly) {
		android.text.SpannableStringBuilder sb = new android.text.SpannableStringBuilder();
		boolean any = false;
		for (String line : lines) {
			if (line.trim().isEmpty()) {
				continue;
			}
			boolean problem = isProblem(line);
			if (problemsOnly && !problem) {
				continue;
			}
			any = true;
			int split = 19;
			if (line.length() > split && isTimestamp(line.substring(0, split))) {
				sb.append(line, 0, split);
				sb.setSpan(new android.text.style.ForegroundColorSpan(
						Theme.hint), sb.length() - split, sb.length(),
						android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
				sb.append(line, split, line.length());
			} else {
				sb.append(line);
			}
			int start = sb.length() - line.length();
			sb.setSpan(new android.text.style.ForegroundColorSpan(
					(problem ? Theme.err : Theme.text2)), start, sb.length(),
					android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
			sb.append('\n');
		}
		if (!any) {
			sb.append(getString(R.string.no_logs));
		}
		return sb;
	}

	private int countProblems(String[] lines) {
		int n = 0;
		for (String l : lines) {
			if (!l.trim().isEmpty() && isProblem(l)) {
				n++;
			}
		}
		return n;
	}

	private static boolean isProblem(String line) {
		String l = line.toLowerCase(java.util.Locale.ROOT);
		return l.contains("error") || l.contains("fatal") || l.contains("panic")
				|| l.contains("warn") || l.contains("failed") || l.contains("denied");
	}

	private static boolean isTimestamp(String s) {
		if (s.length() < 19) {
			return false;
		}
		// Accept both the daemon's RFC3339 ("2026-11-07T13:13:47") and the
		// module scripts' classic ("2026/11/07 13:13:47"). Only the date
		// separator differs; HH:MM:SS sits at the same offsets.
		boolean dateOk = s.charAt(4) == '/' && s.charAt(7) == '/'
				|| s.charAt(4) == '-' && s.charAt(7) == '-';
		boolean sepOk = s.charAt(10) == ' ' || s.charAt(10) == 'T';
		return Character.isDigit(s.charAt(0)) && dateOk && sepOk
				&& s.charAt(13) == ':' && s.charAt(16) == ':';
	}

	private void doLogin() {
		toast(getString(R.string.working));
		new Thread(() -> {
			try {
				final JSONObject r = Api.login();
				ui.post(() -> {
					if (!r.optBoolean("ok", true)) {
						String why = r.optString("raw", "");
						Sheet.info(this, getString(R.string.sign_in),
								why.trim().isEmpty()
										? getString(R.string.no_login_url) : why.trim());
						return;
					}
					if (r.optBoolean("alreadyLoggedIn", false)) {
						toast(getString(R.string.already_signed_in));
						refresh();
						return;
					}
					String url = r.optString("url", "");
					if (url.isEmpty()) {
						String raw = r.optString("raw", "").trim();
						Sheet.info(this, getString(R.string.sign_in),
								raw.isEmpty()
										? getString(R.string.no_login_url)
										: raw);
						return;
					}
					open(url);
					toast(getString(R.string.sign_in_opened));
				});
			} catch (Exception e) {
				ui.post(() -> toast(getString(R.string.failed, errorText(e))));
			}
		}).start();
	}

	private void confirmWirelessAdb(boolean on) {
		if (!on) {
			setWirelessAdb(false);
			return;
		}
		Sheet s = Sheet.card(this)
				.title(getString(R.string.wireless_adb_switch))
				.message(getString(R.string.wireless_adb_confirm));
		s.primary(getString(R.string.wireless_adb_turn_on),
				() -> setWirelessAdb(true));
		s.secondary(getString(android.R.string.cancel), () -> {
			if (status != null) {
				render(status);
			}
		});
		s.show();
	}

	private void setWirelessAdb(boolean on) {
		new Thread(() -> {
			try {
				Api.adbWireless(on);
				ui.post(() -> {
					toast(getString(on ? R.string.wireless_adb_on_toast
							: R.string.wireless_adb_off_toast));
					refresh();
				});
			} catch (Exception e) {
				ui.post(() -> {
					toast(getString(R.string.failed, errorText(e)));
					if (status != null) {
						render(status);
					}
				});
			}
		}).start();
	}

	private String tsIpv4(JSONObject st) {
		return tsAddress(st, false);
	}

	private String tsAddress(JSONObject st, boolean ipv6) {
		JSONObject self = st == null ? null : st.optJSONObject("self");
		if (self == null) {
			return "";
		}
		JSONArray ips = self.optJSONArray("tailscaleIPs");
		if (ips == null) {
			return "";
		}
		for (int i = 0; i < ips.length(); i++) {
			String ip = ips.optString(i, "");
			if (ipv6 ? ip.indexOf(':') >= 0 : ip.indexOf('.') > 0 && ip.indexOf(':') < 0) {
				return ip;
			}
		}
		return "";
	}

	private void confirmSignOut() {
		Sheet.confirm(this, getString(R.string.sign_out),
				getString(R.string.sign_out_confirm),
				getString(R.string.sign_out), true, () -> {
					new Thread(() -> {
						try {
							Api.logout();
							ui.post(() -> {
								toast(getString(R.string.signed_out));
								refresh();
							});
						} catch (Exception e) {
							ui.post(() -> toast(getString(R.string.failed,
									errorText(e))));
						}
					}).start();
				});
	}

	private void openRootManager() {
		String[] managers = {
				"com.resukisu.resukisu",
				"me.weishu.kernelsu",
				"com.topjohnwu.magisk",
				"me.bmax.apatch",
				"eu.chainfire.supersu",
				"com.noshufou.android.su",
				"com.koushikdutta.supertool",
		};
		for (String pkg : managers) {
			try {
				Intent i = getPackageManager().getLaunchIntentForPackage(pkg);
				if (i != null) {
					i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
					startActivity(i);
					return;
				}
			} catch (Exception ignored) {
			}
		}
		openAppSettings();
	}

	private void openAppSettings() {
		try {
			startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
					Uri.fromParts("package", getPackageName(), null)));
		} catch (Exception ignored) {
		}
	}

	private void open(String url) {
		try {
			startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
		} catch (Exception e) {
			toast(getString(R.string.no_browser));
		}
	}

	private LinearLayout group(LinearLayout parent, String heading) {
		return group(parent, heading, null);
	}

	private LinearLayout group(LinearLayout parent, String heading, String trailing) {
		if (heading != null) {
			LinearLayout head = Ui.section(this, heading);
			if (trailing != null && !trailing.isEmpty()) {
				View gap = new View(this);
				head.addView(gap, new LinearLayout.LayoutParams(0, 1, 1f));
				TextView tail = Ui.label(this, trailing, 12f, Theme.text2);
				tail.setTypeface(null, android.graphics.Typeface.BOLD);
				head.addView(tail);
			}
			parent.addView(head);
		} else {
			LinearLayout.LayoutParams s = new LinearLayout.LayoutParams(
					ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
			s.topMargin = dp(18);
			parent.addView(new View(this), s);
		}

		LinearLayout g = new LinearLayout(this);
		g.setOrientation(LinearLayout.VERTICAL);
		g.setBackground(Ui.cardBg(this));
		g.setClipToOutline(true);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		parent.addView(g, lp);
		return g;
	}

	private void line(LinearLayout g) {
		if (g.getChildCount() == 0) {
			return;
		}
		View v = new View(this);
		v.setBackgroundColor(Theme.hairline);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, 1);
		lp.leftMargin = dp(18);
		lp.rightMargin = dp(18);
		g.addView(v, lp);
	}

	private TextView value(LinearLayout g, String label, String v) {
		return value(g, 0, label, v);
	}

	private TextView value(LinearLayout g, int icon, String label, String v) {
		line(g);
		LinearLayout row = row();

		if (icon != 0) {
			row.addView(Ui.iconTile(this, icon, Theme.accentDim, Theme.accent, 40),
					tileParams());
		}

		TextView l = Ui.label(this, label, 15f, Theme.text);
		l.setMaxLines(2);
		row.addView(l, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		TextView val = Ui.label(this, v, 13.5f, Theme.text2);
		val.setMaxWidth(getResources().getDisplayMetrics().widthPixels * 2 / 5);
		val.setMaxLines(2);
		val.setGravity(Gravity.END);
		val.setEllipsize(android.text.TextUtils.TruncateAt.END);
		LinearLayout.LayoutParams vlp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		vlp.leftMargin = dp(14);
		row.addView(val, vlp);
		g.addView(row);
		return val;
	}

	private void copyRow(LinearLayout g, String label, String v) {
		copyRow(g, 0, label, v);
	}

	private void copyRow(LinearLayout g, int icon, String label, String v) {
		line(g);
		LinearLayout row = row();
		row.setBackground(Ui.press(this, 24f));
		row.setClickable(true);
		row.setOnClickListener(x -> copy(v));
		Ui.pressable(row);

		if (icon != 0) {
			row.addView(Ui.iconTile(this, icon, Theme.accentDim, Theme.accent, 40),
					tileParams());
		}

		TextView l = Ui.label(this, label, 15f, Theme.text);
		l.setMaxLines(2);
		row.addView(l, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		TextView val = Ui.label(this, v, 13.5f, Theme.text2);
		val.setMaxWidth(getResources().getDisplayMetrics().widthPixels * 2 / 5);
		val.setSingleLine(true);
		val.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
		row.addView(val);

		ImageView cp = new ImageView(this);
		cp.setImageResource(R.drawable.ic_copy);
		cp.setColorFilter(Theme.hint);
		LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(dp(16), dp(16));
		clp.leftMargin = dp(12);
		row.addView(cp, clp);
		g.addView(row);
	}

	private View action(LinearLayout g, String title, String sub, View.OnClickListener l) {
		return action(g, 0, title, sub, l);
	}

	private View action(LinearLayout g, int icon, String title, String sub,
			View.OnClickListener l) {
		line(g);
		LinearLayout row = row();

		if (icon != 0) {
			row.addView(Ui.iconTile(this, icon, Theme.accentDim, Theme.accent, 40),
					tileParams());
		}

		LinearLayout col = col();
		TextView t = Ui.label(this, title, 15.5f, Theme.text);
		t.setId(R.id.rowTitle);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		t.setMaxLines(2);
		t.setEllipsize(android.text.TextUtils.TruncateAt.END);
		col.addView(t);

		if (sub != null && !sub.isEmpty()) {
			TextView s = Ui.label(this, sub, 12.5f, Theme.text2);
			s.setId(R.id.rowSub);
			s.setPadding(0, dp(3), 0, 0);
			s.setMaxLines(2);
			s.setLineSpacing(dp(2), 1f);
			col.addView(s);
		}

		row.addView(col, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		if (l != null) {
			ImageView chev = new ImageView(this);
			chev.setImageResource(R.drawable.ic_chevron);
			chev.setColorFilter(Theme.hint);
			LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(dp(17), dp(17));
			clp.leftMargin = dp(10);
			row.addView(chev, clp);
			row.setBackground(Ui.press(this, 24f));
			row.setClickable(true);
			row.setOnClickListener(l);
			Ui.pressable(row);
		}
		g.addView(row);
		return row;
	}

	private Ui.Toggle addSwitch(LinearLayout g, String title, String sub, boolean on,
			OnChecked l) {
		return addSwitch(g, 0, title, sub, on, l);
	}

	private Ui.Toggle addSwitch(LinearLayout g, int icon, String title, String sub, boolean on,
			OnChecked l) {
		line(g);
		LinearLayout row = row();

		if (icon != 0) {
			row.addView(Ui.iconTile(this, icon, Theme.accentDim, Theme.accent, 40),
					tileParams());
		}

		LinearLayout col = col();

		TextView t = Ui.label(this, title, 15.5f, Theme.text);
		t.setId(R.id.rowTitle);
		t.setTypeface(null, android.graphics.Typeface.BOLD);
		col.addView(t);

		if (sub != null && !sub.isEmpty()) {
			TextView s = Ui.label(this, sub, 12.5f, Theme.text2);
			s.setId(R.id.rowSub);
			s.setPadding(0, dp(3), 0, 0);
			s.setMaxLines(3);
			s.setLineSpacing(dp(2), 1f);
			col.addView(s);
		}
		row.addView(col, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		Ui.Toggle sw = Ui.toggle(this, on);
		row.addView(sw);

		if (l != null) {
			sw.setOnCheckedChangeListener(l::on);
			row.setBackground(Ui.press(this, 24f));
			row.setClickable(true);
			// The whole row is a bigger target, but a disabled switch must stay
			// disabled: performClick() does not check enabled itself.
			row.setOnClickListener(v -> {
				if (sw.isEnabled()) {
					sw.performClick();
				}
			});
			Ui.pressable(row);
		}
		g.addView(row);
		return sw;
	}

	private LinearLayout.LayoutParams tileParams() {
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(40), dp(40));
		lp.rightMargin = dp(14);
		return lp;
	}

	private void plain(LinearLayout g, String text) {
		TextView t = Ui.label(this, text, 14f, Theme.text2);
		t.setPadding(dp(16), dp(16), dp(16), dp(16));
		g.addView(t);
	}

	private LinearLayout row() {
		LinearLayout row = new LinearLayout(this);
		row.setOrientation(LinearLayout.HORIZONTAL);
		row.setGravity(Gravity.CENTER_VERTICAL);
		row.setPadding(dp(18), dp(15), dp(18), dp(15));
		row.setMinimumHeight(dp(68));
		return row;
	}

	private LinearLayout col() {
		LinearLayout c = new LinearLayout(this);
		c.setOrientation(LinearLayout.VERTICAL);
		return c;
	}

	private interface OnChecked {
		void on(boolean checked);
	}

	private void note(LinearLayout parent, String text) {
		TextView t = Ui.label(this, text, 13f, Theme.hint);
		t.setLineSpacing(dp(4), 1f);
		t.setPadding(dp(6), dp(16), dp(6), 0);
		parent.addView(t);
	}

	private void toast(String msg) {
		Snack.show(this, msg);
	}

	private int dp(int v) {
		return (int) (v * getResources().getDisplayMetrics().density);
	}
}
