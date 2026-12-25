// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.app.Activity;
import android.content.Intent;
import android.content.res.Configuration;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.LinearLayout;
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
 * service control and software updates.
 *
 * There is no web interface: this app is the whole thing.
 */
public class MainActivity extends Activity {

	private static final String TAG = "TailNova";

	private static final String CONSOLE_URL = "https://login.tailscale.com/admin/machines";
	private static final String DNS_CONSOLE_URL = "https://login.tailscale.com/admin/dns";
	private static final int TAB_SEND = 0;
	private static final int TAB_NETWORK = 1;
	private static final int TAB_SETTINGS = 2;
	private static final int TAB_SYSTEM = 3;
	private static final int TAB_COUNT = 4;
	private static final String STATE_TAB = "mainTab";
	private static final String[] TAB_KEYS = { "send", "network", "settings", "system" };
	private static final String GITHUB_URL = "https://github.com/AISYLE5/TailNova";
	private static final int REQ_PICK = 1001;
	/** SAF tree picker for the Taildrop receive folder. */
	private static final int REQ_TREE = 1002;

	private final Handler ui = new Handler(Looper.getMainLooper());

	private final StatusMonitor monitor = new StatusMonitor(ui, new StatusMonitor.Listener() {
		@Override public void updated(JSONObject st) {
			render(st);

		}
		@Override public void failed(Exception error) {
			renderOffline(error);
		}
	});

	/** Stable node ID -> peer. Host names may be duplicated. */
	private final Map<String, Api.Peer> peers = new LinkedHashMap<>();
	/** The same peers, parsed once per status document. */
	private List<Api.Peer> peerList = new ArrayList<>();
	/** The subset that is currently reachable. Sending is allowed to these only. */
	private final Set<String> onlinePeers = new LinkedHashSet<>();
	/** peers ticked as send targets. */
	private final Set<String> chosen = new LinkedHashSet<>();

	private TextView statusView;
	private View dotView;

	private LinearLayout pSend, sendFooter;
	private final PeerAdapter peerAdapter = new PeerAdapter();
	private int footerCount = -1;
	private boolean footerSignedIn;
	private LinearLayout pNetwork, networkPrefs;
	private final ControlMutation controlMutation = new ControlMutation();
	private final List<java.util.function.Consumer<JSONObject>> networkBindings = new ArrayList<>();
	private final List<java.util.function.Consumer<JSONObject>> settingsBindings = new ArrayList<>();
	private final List<java.util.function.Consumer<JSONObject>> systemBindings = new ArrayList<>();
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
	private PageAvailability pageAvailability = PageAvailability.LOADING;
	private int pendingRestoredTab = TAB_SEND;
	/** Which tab bodies are stale. Only the visible one is rebuilt. */
	private final boolean[] dirty = new boolean[TAB_COUNT];
	private final boolean[] built = new boolean[TAB_COUNT];
	private final View[] pages = new View[TAB_COUNT];
	private PageHost pageHost;
	private FloatingNavHost navBar;
	private int styledTab = -1;
	private long pageMotionUntil;
	private boolean resumed;

	// Defer work only while the visible page is moving.
	private final Runnable preparePage = new Runnable() {
		@Override public void run() {
			if (!resumed || status == null) return;
			long remaining = pageMotionUntil - SystemClock.uptimeMillis();
			if (remaining > 0) {
				ui.postDelayed(this, remaining);
				return;
			}
			buildTab(currentTab);
			schedulePagePreparation();
		}
	};
	private volatile String latestVersion = "";

	private final List<Uri> pendingUris = new ArrayList<>();
	/** Destinations of the in-flight picker, handed straight to dispatch. */
	private final List<String> lastPick = new ArrayList<>();
	private String defaultTargets = "";

	private PullRefresh pullRefresh;

	@Override
	protected void attachBaseContext(android.content.Context base) {
		super.attachBaseContext(AppLanguage.localized(base));
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		// Resolve Material You before the layout is inflated: the theme
		// resource has to be in place before the first view exists.
		Theme.apply(this);
		setContentView(R.layout.activity_main);

		statusView = findViewById(R.id.status);
		dotView = findViewById(R.id.dot);
		pSend = col();
		sendFooter = col();
		android.widget.ListView list = findViewById(R.id.scrollSend);
		list.setItemsCanFocus(true);
		list.addHeaderView(pSend, null, false);
		list.addFooterView(sendFooter, null, false);
		list.setAdapter(peerAdapter);
		pNetwork = findViewById(R.id.pNetwork);
		pNetwork.addView(Ui.pageTitle(this, R.string.nav_network));
		networkPrefs = col();
		pNetwork.addView(networkPrefs);
		buildNetwork(null);
		pSettings = findViewById(R.id.pSettings);
		pSystem = findViewById(R.id.pSystem);
		styleChrome();

		pages[TAB_SEND] = findViewById(R.id.scrollSend);
		pages[TAB_NETWORK] = findViewById(R.id.scrollNetwork);
		pages[TAB_SETTINGS] = findViewById(R.id.scrollSettings);
		pages[TAB_SYSTEM] = findViewById(R.id.scrollSystem);
		pageHost = findViewById(R.id.pageHost);
		navBar = findViewById(R.id.navBar);
		navs[TAB_SEND] = findViewById(R.id.navSend);
		navs[TAB_NETWORK] = findViewById(R.id.navNetwork);
		navs[TAB_SETTINGS] = findViewById(R.id.navSettings);
		navs[TAB_SYSTEM] = findViewById(R.id.navSystem);
		for (int i = 0; i < navs.length; i++) {
			final int n = i;
			navs[i].setOnClickListener(v -> tab(n));
		}
		updateNavigation();

		navBar.setListener(new FloatingNavHost.Listener() {
			@Override public void preview(int index) { styleTabs(tabAvailable(index) ? index : currentTab); }
			@Override public void select(int index) { tab(index); }
		});
		applyWindowInsets();

		pullRefresh = new PullRefresh(findViewById(R.id.pullSpinner), ui);

		android.content.Intent launch = getIntent();
		// A recreated activity (process death, not rotation: the manifest
		// handles those) already restores its staged files in
		// onRestoreInstanceState. Capturing the launch intent again would
		// append the same share a second time.
		if (savedInstanceState == null) {
			captureShare(launch);
		}
		pendingRestoredTab = restoreTab(savedInstanceState);
		tab(TAB_SEND, false);
		if (savedInstanceState == null) cleanCache();
		askNotificationPermission();
	}

	private static final int REQ_NOTIFY = 4242;

	private void askNotificationPermission() {
		if (android.os.Build.VERSION.SDK_INT < 33) return;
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

	private void releasePending() {
		for (Uri uri : pendingUris) {
			if ("file".equals(uri.getScheme()) && uri.getPath() != null) Stage.release(new java.io.File(uri.getPath()));
		}
		pendingUris.clear();
	}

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
			if (!Stage.busy(f) && f.lastModified() < before) {
				//noinspection ResultOfMethodCallIgnored
				f.delete();
			}
		}
	}

	@Override
	protected void onNewIntent(android.content.Intent intent) {
		super.onNewIntent(intent);
		setIntent(intent);
		captureShare(intent);
		tab(TAB_SEND);
		if (resumed && SendService.OPEN.equals(intent.getAction()) && SendService.current() != null) showSend(SendService.current());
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
		out.putString(STATE_TAB, TAB_KEYS[pendingRestoredTab != TAB_SEND ? pendingRestoredTab : currentTab]);
	}

	@Override
	protected void onRestoreInstanceState(android.os.Bundle in) {
		super.onRestoreInstanceState(in);
		ArrayList<String> staged = in.getStringArrayList("pending");
		if (staged != null) {
			for (String s : staged) {
				try {
					Uri uri = Uri.parse(s);
					pendingUris.add(uri);
					if ("file".equals(uri.getScheme()) && uri.getPath() != null) Stage.retain(new java.io.File(uri.getPath()));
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
		resumed = true;
		if (SendService.current() != null) showSend(SendService.current());
		schedulePagePreparation();
		monitor.start();
	}

	@Override
	protected void onPause() {
		super.onPause();
		resumed = false;
		if (pullRefresh != null) pullRefresh.reset();
		detachSend();
		ui.removeCallbacks(preparePage);
		monitor.stop();
	}

	@Override
	protected void onDestroy() {
		super.onDestroy();
		if (pullRefresh != null) pullRefresh.reset();
		detachSend();
		releasePending();
		ui.removeCallbacksAndMessages(null);
	}

	private void captureShare(android.content.Intent in) {
		if (in == null || in.getAction() == null) {
			return;
		}
		String a = in.getAction();
		if (android.content.Intent.ACTION_SEND.equals(a)) {
			Uri u = sharedStream(in);
			if (u != null && "content".equals(u.getScheme())) {
				pendingUris.add(u);
			} else {
				addSharedText(in.getStringExtra(android.content.Intent.EXTRA_TEXT));
			}
		} else if (android.content.Intent.ACTION_SEND_MULTIPLE.equals(a)) {
			ArrayList<?> list = sharedStreams(in);
			if (list != null) {
				for (Object item : list) {
					if (item instanceof Uri && "content".equals(((Uri) item).getScheme())) {
						pendingUris.add((Uri) item);
					}
				}
			}
			addSharedText(in.getStringExtra(android.content.Intent.EXTRA_TEXT));
		}
		if (!pendingUris.isEmpty()) {
			dirty[TAB_SEND] = true;
			refresh();
		}
	}

	// API 26–32 lack typed getters; API 33 has a Parcelable type-checking bug
	// (b/232589966). Validate externally supplied values on these versions.
	@SuppressWarnings("deprecation")
	private static Uri sharedStream(Intent in) {
		if (android.os.Build.VERSION.SDK_INT >= 34) {
			return in.getParcelableExtra(Intent.EXTRA_STREAM, Uri.class);
		}
		android.os.Parcelable value = in.getParcelableExtra(Intent.EXTRA_STREAM);
		return value instanceof Uri ? (Uri) value : null;
	}

	@SuppressWarnings("deprecation") // Same API 26–33 compatibility as sharedStream.
	private static ArrayList<?> sharedStreams(Intent in) {
		if (android.os.Build.VERSION.SDK_INT >= 34) {
			return in.getParcelableArrayListExtra(Intent.EXTRA_STREAM, Uri.class);
		}
		return in.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
	}

	private void addSharedText(String text) {
		clipboard.acceptSharedText(text);
	}

	private void addClipboardFiles(List<Uri> uris, boolean image) {
		if (!image) {
			pendingUris.addAll(uris);
			buildSend();
			return;
		}
		new Thread(() -> {
			for (Uri uri : uris) {
				try {
					java.io.File file = Stage.image(getApplicationContext(), uri);
					// Activity teardown clears our status handler. The image
					// handoff must still run to release its retained cache file.
					runOnUiThread(() -> {
						if (isDestroyed() || isFinishing()) { Stage.discard(file); return; }
						pendingUris.add(Uri.fromFile(file));
						buildSend();
					});
				} catch (Exception error) {
					runOnUiThread(() -> {
						if (!isDestroyed() && !isFinishing()) toast(getString(R.string.send_no_files));
					});
				}
			}
		}, "tailnova-clipboard-image").start();
	}

	private static int restoreTab(Bundle saved) {
		if (saved == null) return TAB_SEND;
		int tab = Arrays.asList(TAB_KEYS).indexOf(saved.getString(STATE_TAB));
		return tab >= 0 ? tab : TAB_SEND;
	}

	private void tab(int n) {
		pendingRestoredTab = TAB_SEND;
		tab(n, true);
	}

	private void tab(int n, boolean animate) {
		if (n < 0 || n >= navs.length) {
			n = TAB_SEND;
		}
		if (!tabAvailable(n)) {
			navBar.select(currentTab, true);
			styleTabs(currentTab);
			return;
		}
		int prev = currentTab;
		currentTab = n;
		boolean moved = prev != n;
		boolean motion = moved && animate && android.animation.ValueAnimator.areAnimatorsEnabled();
		if (moved) {
			pageMotionUntil = motion ? SystemClock.uptimeMillis() + PageHost.TRANSITION_MS : 0;
			navs[prev].setSelected(false);
		}
		navs[n].setSelected(true);
		styleTabs(n);
		navBar.select(n, motion);
		pageHost.showPage(this, pages, n, motion ? Integer.compare(n, prev) : 0);

		buildVisible();
	}

	/** A scrub previews the selection without loading any intermediate page. */
	private void styleTabs(int index) {
		int previous = styledTab;
		if (previous == index) return;
		styledTab = index;
		for (int i = 0; i < navs.length; i++) {
			if (previous >= 0 && i != previous && i != index) continue;
			boolean on = i == index;
			int color = on ? Theme.primary : Theme.text2;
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
			statusView.setTextColor(Theme.text2);
		}
		View pull = findViewById(R.id.pullSpinner);
		if (pull instanceof ImageView) {
			((ImageView) pull).setColorFilter(Theme.accent);
			android.graphics.drawable.GradientDrawable chip = new android.graphics.drawable.GradientDrawable();
			chip.setShape(android.graphics.drawable.GradientDrawable.OVAL);
			chip.setColor(Theme.surfaceContainerHigh);
			pull.setBackground(chip);
			pull.setElevation(dp(3));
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
		try {
			Intent files = ReceiveFolderOpener.openIntent(this);
			if (files != null) {
				startActivity(files);
				return;
			}
			Log.w(TAG, "open receive folder unresolved: " + Store.folderViewer(this));
		} catch (android.content.ActivityNotFoundException | SecurityException e) {
			// System app was disabled or the folder grant changed after resolution.
			Log.w(TAG, "open receive folder failed", e);
		}
		toast(Store.folderViewer(this).isEmpty() ? Store.receivePath(this)
				: getString(R.string.folder_unavailable));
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
		Intent i = ReceiveFolderOpener.pickIntent(this);
		if (i == null) {
			toast(getString(R.string.folder_unavailable));
			return;
		}
		try {
			startActivityForResult(i, REQ_TREE);
		} catch (Exception e) {
			toast(getString(Store.folderViewer(this).isEmpty()
					? R.string.receive_folder_bad : R.string.folder_unavailable));
		}
	}

	private void adoptReceiveResult(Intent data) {
		Uri tree = data.getData();
		if (tree != null) {
			adoptReceiveTree(tree);
			return;
		}
		// Third-party pickers return the chosen directory as a plain path.
		String path = usableReceivePath(ReceiveFolderOpener.pickedPath(data));
		if (path == null) {
			toast(getString(R.string.receive_folder_bad));
			return;
		}
		writeReceiveDir(path, null, false);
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
		writeReceiveDir(path, tree, false);
	}

	private void resetReceiveFolder() {
		writeReceiveDir(Store.defaultDir().getAbsolutePath(), null, true);
	}

	private void writeReceiveDir(String path, Uri tree, boolean reset) {
		new Thread(() -> {
			try {
				Store.setReceive(this, path, tree == null ? null : tree.toString(), reset);
				ui.post(() -> {
					if (isDestroyed()) return;
					toast(reset ? getString(R.string.receive_folder_reset_done)
							: getString(R.string.receive_folder_changed, Store.receiveLabel(this)));
					dirty[TAB_SETTINGS] = true;
					buildVisible();
				});
			} catch (Exception error) {
				ui.post(() -> toast(getString(R.string.receive_folder_failed, errorText(error))));
			}
		}, "tailnova-receive-dir").start();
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
			return usableReceivePath(new java.io.File(base, rel).getPath());
		} catch (Exception e) {
			return null;
		}
	}

	/** Only usable paths on this phone's shared storage can receive files. */
	private static String usableReceivePath(String raw) {
		if (raw == null || raw.isEmpty() || raw.indexOf('\0') >= 0) return null;
		try {
			String path = new java.io.File(raw).getCanonicalPath();
			return path.startsWith("/storage/") && path.indexOf('\n') < 0 && path.indexOf('\r') < 0
					? path : null;
		} catch (Exception e) {
			return null;
		}
	}

	boolean isPullRefreshing() { return pullRefresh != null && pullRefresh.refreshing(); }

	void drawPull(View page, float distance, int trigger) {
		if (pullRefresh != null) pullRefresh.drag(page, distance, trigger);
	}

	void finishPull(View page, boolean fire) {
		if (pullRefresh != null && pullRefresh.release(page, fire)) monitor.refresh(pullRefresh::complete);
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
				android.graphics.Rect bars = legacySystemInsets(insets);
				top = bars.top;
				bottom = bars.bottom;
				left = bars.left;
				right = bars.right;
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

	// WindowInsets.Type and getInsets are unavailable below API 30.
	@SuppressWarnings("deprecation")
	private static android.graphics.Rect legacySystemInsets(android.view.WindowInsets insets) {
		return new android.graphics.Rect(insets.getSystemWindowInsetLeft(),
				insets.getSystemWindowInsetTop(), insets.getSystemWindowInsetRight(),
				insets.getSystemWindowInsetBottom());
	}

	// Give the last row of every page enough scroll range to clear the overlay.
	private void reserveNavSpace(View bar) {
		int gap = bar.getHeight() + ((ViewGroup.MarginLayoutParams) bar.getLayoutParams()).bottomMargin + dp(16);
		for (View page : new View[]{sendFooter, pNetwork, pSettings, pSystem}) {
			if (page.getPaddingBottom() != gap) {
				page.setPadding(page.getPaddingLeft(), page.getPaddingTop(), page.getPaddingRight(), gap);
			}
		}
	}

	// Use the same policy for taps, swipes, scrubbing and restored pages.
	private boolean tabAvailable(int index) {
		return pageAvailability.allows(index);
	}

	private void updateNavigation() {
		for (int i = 0; i < navs.length; i++) {
			boolean available = tabAvailable(i);
			navs[i].setEnabled(available);
			navs[i].setAlpha(available ? 1f : 0.42f);
		}
	}


	private void render(JSONObject st) {
		monitor.invalidate();
		JSONObject old = status;
		status = st;
		String latest = st.optString("latest");
		latestVersion = latest.equals(st.optString("version")) ? "" : latest;
		pSend.setGravity(Gravity.NO_GRAVITY);
		pageAvailability = PageAvailability.READY;
		updateNavigation();
		applyHeader(st);

		boolean accountChanged = old != null && !old.optString("account").equals(st.optString("account"));
		if (accountChanged) chosen.clear();
		if (old == null || accountChanged) {
			String key = targetKey();
			defaultTargets = key == null ? "" : getPreferences(0).getString(key, "");
		}
		boolean changed = old == null || accountChanged || !sameJson(old.opt("peers"), st.opt("peers"));
		if (changed) indexPeers(st);
		dirty[TAB_SEND] |= changed || different(old, st, "daemon") || signedIn(old) != signedIn(st);
		dirty[TAB_NETWORK] |= different(old, st, "prefs", "backend", "daemon", "network", "exitNode");
		dirty[TAB_SETTINGS] |= different(old, st, "prefs", "backend", "daemon", "adbPort", "self", "account");
		dirty[TAB_SYSTEM] |= different(old, st, "daemon", "module", "version", "latest", "self", "tailnet", "exitNode");
		if (pendingRestoredTab != TAB_SEND) {
			int restored = pendingRestoredTab;
			pendingRestoredTab = TAB_SEND;
			tab(restored, false);
		} else {
			buildVisible();
		}
	}

	/** Re-index the peer list from a fresh status document. */
	private void indexPeers(JSONObject st) {
		peerList = Api.peersFrom(st);
		for (int i = 0; i < peerList.size(); i++) {
			Api.Peer peer = peerList.get(i);
			Api.Peer previous = peers.get(peer.id);
			if (peer.sameAs(previous)) peerList.set(i, previous);
		}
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

	/** Show a cached body during motion and refresh it only once the page settles. */
	private void buildVisible() {
		if (!built[currentTab] || SystemClock.uptimeMillis() >= pageMotionUntil) {
			buildTab(currentTab);
		}
		schedulePagePreparation();
	}

	private List<java.util.function.Consumer<JSONObject>> bindings(int tab) {
		switch (tab) {
			case TAB_NETWORK: return networkBindings;
			case TAB_SETTINGS: return settingsBindings;
			case TAB_SYSTEM: return systemBindings;
			default: throw new IllegalArgumentException("not a settings page");
		}
	}

	private void bind(int tab, JSONObject initial, java.util.function.Consumer<JSONObject> binding) {
		bindings(tab).add(binding);
		binding.accept(initial);
	}

	private void bindPage(int tab, JSONObject st) {
		for (java.util.function.Consumer<JSONObject> binding : bindings(tab)) binding.accept(st);
	}

	private void syncControls() {
		if (status == null) return;
		for (int i = TAB_NETWORK; i < TAB_COUNT; i++) if (built[i]) {
			if (i == currentTab) bindPage(i, status);
			else dirty[i] = true;
		}
	}

	private boolean buildTab(int tab) {
		if (status == null || !dirty[tab]) return false;
		if (tab == TAB_SEND) buildSend();
		else if (built[tab]) bindPage(tab, status);
		else {
			bindings(tab).clear();
			switch (tab) {
				case TAB_NETWORK: buildNetwork(status); break;
				case TAB_SETTINGS: buildSettings(status); break;
				case TAB_SYSTEM: buildSystem(status); break;
				default: return false;
			}
		}
		dirty[tab] = false;
		built[tab] = true;
		return true;
	}

	private void schedulePagePreparation() {
		ui.removeCallbacks(preparePage);
		if (!resumed || status == null) return;
		boolean visibleDirty = dirty[currentTab];
		if (visibleDirty) {
			long remaining = pageMotionUntil - SystemClock.uptimeMillis();
			ui.postDelayed(preparePage, Math.max(96, remaining + 32));
		}
	}

	private void refresh() { monitor.refresh(); }

	private void applyHeader(JSONObject st) {
		String backend = st.optString("backend", "");
		JSONObject self = st.optJSONObject("self");
		int label;
		int color;
		if (daemonStarting(st)) {
			label = R.string.connecting;
			color = Theme.warn;
		} else if (!daemonUp(st)) {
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
	}

	private void setHeaderStatus(int label, int color) {
		setText(statusView, getString(label));
		dotView.getBackground().mutate().setTint(color);
	}


	private void renderOffline(Exception error) {
		boolean slow = error instanceof Api.Slow;
		// A verified module can be briefly busy while applying a user operation.
		// Keep the current rows until the operation or next status read resolves.
		if (slow && status != null && controlMutation.active()) return;
		boolean noRoot = error instanceof Root.Denied;
		String detail = noRoot ? null : error.getMessage();

		setHeaderStatus(slow ? R.string.daemon_slow_short
				: noRoot ? R.string.need_root_short : R.string.module_broken_short,
				slow || noRoot ? Theme.warn : Theme.err);

		// A Root grant does not establish that the module is installed.
		pageAvailability = pageAvailability.afterFailure(slow);
		pendingRestoredTab = TAB_SEND;
		status = null;
		ui.removeCallbacks(preparePage);
		Arrays.fill(built, false);
		networkBindings.clear();
		settingsBindings.clear();
		systemBindings.clear();
		updateNavigation();
		if (!tabAvailable(currentTab)) tab(TAB_SEND, false);
		pSend.removeAllViews();
		sendFooter.removeAllViews();
		footerCount = -1;
		peerAdapter.submit(java.util.Collections.emptyList());
		buildNetwork(null);
		pSettings.removeAllViews();
		pSystem.removeAllViews();
		sendBtn = null;
		updateRow = null;
		updateTitle = null;
		updateSub = null;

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

	private static boolean daemonStarting(JSONObject st) {
		return st != null && "starting".equals(st.optString("daemon", ""));
	}

	private static boolean signedIn(JSONObject st) {
		return st != null && "Running".equals(st.optString("backend", ""));
	}


	private void buildSend() {
		pSend.removeAllViews();
		pSend.addView(Ui.pageTitle(this, R.string.nav_send));

		if (chosen.isEmpty() && !defaultTargets.isEmpty()) {
			for (String n : defaultTargets.split(",")) {
				if (onlinePeers.contains(n)) {
					chosen.add(n);
				}
			}
		}

		if (!daemonUp(status)) {
			if (!daemonStarting(status)) stoppedCard();
		} else if (!signedIn(status)) {
			signInCard();
		}

		LinearLayout t = group(pSend, getString(R.string.choose_devices),
				peerList.isEmpty() ? null
						: getString(R.string.send_online, onlinePeers.size()));
		if (peerList.isEmpty()) {
			emptyPeers(t);
		} else {
			// Device rows live in the adapter below the heading.
			t.setVisibility(View.GONE);
		}
		peerAdapter.submit(peerList);
		if (footerCount == pendingUris.size() && footerSignedIn == signedIn(status)) {
			updateSendButton();
			return;
		}
		footerCount = pendingUris.size();
		footerSignedIn = signedIn(status);
		sendFooter.removeAllViews();
		LinearLayout content = group(sendFooter, getString(R.string.send_content));
		content.setBackground(null);
		content.setClipToOutline(false);
		if (!pendingUris.isEmpty()) {
			pendingCard(content);
		}

		// File selection and text transfer share the selected recipients above.
		sendBtn = Ui.tonal(this, getString(R.string.send_files));
		sendBtn.setCompoundDrawablePadding(dp(10));
		sendBtn.setOnClickListener(v -> onSendPressed());
		Ui.pressable(sendBtn);
		LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, dp(52));
		if (!pendingUris.isEmpty()) slp.topMargin = dp(8);
		content.addView(sendBtn, slp);
		if (signedIn(status)) {
			clipboard.attach(content);
		}

		updateSendButton();
	}

	/** Read-only overview; keep the card and labels attached as status changes. */
	private void systemHero(JSONObject st) {
		LinearLayout hero = Ui.heroCard(this);
		hero.setPadding(dp(16), dp(14), dp(16), dp(16));
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.topMargin = dp(4);
		pSystem.addView(hero, lp);
		TextView name = Ui.label(this, "", 25f, Theme.text);
		name.setTypeface(null, android.graphics.Typeface.BOLD);
		name.setMaxLines(2);
		name.setEllipsize(android.text.TextUtils.TruncateAt.END);
		hero.addView(name, new LinearLayout.LayoutParams(-1, -2));
		bind(TAB_SYSTEM, st, snapshot -> {
			JSONObject self = snapshot.optJSONObject("self");
			String host = self == null ? "" : self.optString("host", "");
			setText(name, host.isEmpty() ? getString(R.string.this_device) : host);
		});

		LinearLayout network = col();
		LinearLayout.LayoutParams networkLp = new LinearLayout.LayoutParams(-1, -2);
		networkLp.topMargin = dp(12);
		hero.addView(network, networkLp);
		overviewRow(network, R.string.ipv4, snapshot -> tsAddress(snapshot, false), true, st);
		overviewRow(network, R.string.ipv6, snapshot -> tsAddress(snapshot, true), true, st);
		overviewRow(network, R.string.system_exit_node, snapshot -> {
			JSONObject exit = snapshot.optJSONObject("exitNode");
			return exit == null ? null : exit.optString("ip", "");
		}, false, st);
	}

	private void overviewRow(LinearLayout parent, int label, java.util.function.Function<JSONObject, String> value,
			boolean address, JSONObject initial) {
		LinearLayout row = new LinearLayout(this);
		row.setGravity(Gravity.CENTER_VERTICAL);
		LinearLayout contents = col();
		contents.setPadding(dp(2), dp(5), 0, dp(5));
		contents.addView(Ui.label(this, getString(label), 11f, Theme.text2));
		TextView text = Ui.label(this, "", 13f, Theme.text);
		text.setTypeface(null, android.graphics.Typeface.BOLD);
		text.setPadding(0, dp(3), 0, 0);
		if (address) text.setTextDirection(View.TEXT_DIRECTION_LTR);
		contents.addView(text);
		row.addView(contents, new LinearLayout.LayoutParams(0, -2, 1));
		View copyButton = address ? iconButton(R.drawable.ic_copy, Theme.accent, R.string.copy, v -> {
			String current = status == null ? "" : value.apply(status);
			if (current != null && !current.isEmpty()) copy(current);
		}) : null;
		if (copyButton != null) {
			copyButton.setContentDescription(getString(R.string.system_copy_address, getString(label)));
			row.addView(copyButton, new LinearLayout.LayoutParams(dp(48), dp(48)));
		}
		parent.addView(row);
		bind(TAB_SYSTEM, initial, snapshot -> {
			String current = value.apply(snapshot);
			boolean present = current != null && !current.isEmpty();
			row.setVisibility(address || current != null ? View.VISIBLE : View.GONE);
			setText(text, present ? current : "—");
			if (address) {
				android.graphics.Typeface face = present ? android.graphics.Typeface.MONOSPACE : android.graphics.Typeface.DEFAULT_BOLD;
				if (!face.equals(text.getTypeface())) text.setTypeface(face);
				copyButton.setVisibility(present ? View.VISIBLE : View.GONE);
			}
		});
	}

	/** The device list with nothing in it still has to explain itself. */
	private void emptyPeers(LinearLayout g) {
		LinearLayout box = new LinearLayout(this);
		box.setOrientation(LinearLayout.VERTICAL);
		box.setGravity(Gravity.CENTER_HORIZONTAL);
		box.setPadding(dp(28), dp(36), dp(28), dp(36));

		box.addView(Ui.icon(this, R.drawable.ic_device, Theme.hint),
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

	/** What is waiting to go: the files that arrived through the share sheet. */
	private void pendingCard(LinearLayout parent) {
		LinearLayout card = new LinearLayout(this);
		card.setOrientation(LinearLayout.HORIZONTAL);
		card.setGravity(Gravity.CENTER_VERTICAL);
		card.setPadding(dp(4), dp(8), dp(4), dp(8));
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
				ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		parent.addView(card, lp);

		card.addView(Ui.icon(this, R.drawable.ic_send, Theme.accent), settingsIconParams());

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
			releasePending();
			buildSend();
		});
		card.addView(clear);
	}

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
		head.addView(Ui.icon(this, icon, tone),
				settingsIconParams());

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

	private final class PeerAdapter extends android.widget.BaseAdapter {
		private List<Api.Peer> items = java.util.Collections.emptyList();

		void submit(List<Api.Peer> peers) {
			items = peers;
			notifyDataSetChanged();
		}

		@Override public int getCount() { return items.size(); }
		@Override public Api.Peer getItem(int index) { return items.get(index); }
		@Override public long getItemId(int index) { return index; }
		@Override public View getView(int index, View recycled, ViewGroup parent) {
			PeerRow holder = recycled == null ? new PeerRow() : (PeerRow) recycled.getTag();
			holder.bind(getItem(index), index == 0, index == getCount() - 1);
			return holder.row;
		}
	}

	private final class PeerRow {
		final LinearLayout row = row();
		final ImageView device = new ImageView(MainActivity.this);
		final TextView name = Ui.label(MainActivity.this, "", 15.5f, Theme.text);
		final TextView address = Ui.label(MainActivity.this, "", 13f, Theme.text2);
		final TextView state = Ui.label(MainActivity.this, "", 13f, Theme.text2);
		final Ui.Toggle toggle = Ui.toggle(MainActivity.this, false);
		final ImageView send;
		Api.Peer item;
		boolean enabled, top, bottom;

		PeerRow() {
			row.setTag(this);
			row.setPaddingRelative(dp(16), dp(12), dp(4), dp(12));
			row.addView(device, new LinearLayout.LayoutParams(dp(28), dp(28)));
			LinearLayout labels = col();
			labels.setPaddingRelative(dp(12), 0, dp(4), 0);
			name.setTypeface(null, android.graphics.Typeface.BOLD);
			address.setTextDirection(View.TEXT_DIRECTION_LTR);
			for (TextView label : new TextView[]{name, address, state}) {
				label.setSingleLine(true);
				label.setEllipsize(android.text.TextUtils.TruncateAt.END);
				if (label != name) label.setPadding(0, dp(3), 0, 0);
				labels.addView(label);
			}
			row.addView(labels, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
			row.addView(toggle);
			send = (ImageView) iconButton(R.drawable.ic_send, Theme.accent, R.string.send,
					v -> launchPicker(java.util.Collections.singletonList(item.id)));
			row.addView(send, new LinearLayout.LayoutParams(dp(44), dp(44)));
			row.setOnClickListener(v -> select());
			toggle.setOnCheckedChangeListener(on -> select());
		}

		void select() {
			if (!enabled || !onlinePeers.contains(item.id)) {
				toast(getString(R.string.peer_offline_toast));
				return;
			}
			boolean now = chosen.add(item.id);
			if (!now) chosen.remove(item.id);
			toggle.setChecked(now);
			saveTargets();
			updateSendButton();
		}

		void bind(Api.Peer p, boolean first, boolean last) {
			if (item == null || first != top || last != bottom) {
				top = first;
				bottom = last;
				row.setBackground(Ui.groupedRow(MainActivity.this, top, bottom));
			}
			boolean up = p.online && peers.containsKey(p.id);
			toggle.bindChecked(up && chosen.contains(p.id));
			if (item == p && enabled == up) return;
			enabled = up;
			item = p;
			device.setImageResource(Ui.deviceIcon(p.os, p.name));
			device.setColorFilter(up ? Theme.text : Theme.hint);
			name.setText(p.name);
			name.setTextColor(up ? Theme.text : Theme.text2);
			toggle.setEnabled(up);
			toggle.setAlpha(up ? 1f : 0.4f);
			send.setEnabled(up);
			send.setAlpha(up ? 1f : 0.35f);
			send.setColorFilter(up ? Theme.accent : Theme.hint);
			String when = up ? "" : lastSeenLabel(p.lastSeen);
			String link;
			switch (p.link) {
				case "direct": link = getString(R.string.link_direct); break;
				case "derp": link = "DERP " + p.relay; break;
				case "peer": link = getString(R.string.link_peer); break;
				case "idle": link = getString(R.string.link_idle); break;
				default: link = getString(R.string.link_unknown);
			}
			address.setText(p.ip + (p.os.isEmpty() ? "" : "  ·  " + p.os));
			state.setTextColor(up ? Theme.success : Theme.text2);
			state.setText(up ? getString(R.string.peer_online) + "  ·  " + link
					: getString(R.string.peer_offline_label) + (when.isEmpty() ? "" : "  ·  " + when));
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


	private boolean setClipboard(String text) {
		android.content.ClipboardManager cm = (android.content.ClipboardManager)
				getSystemService(CLIPBOARD_SERVICE);
		if (cm == null) return false;
		cm.setPrimaryClip(android.content.ClipData.newPlainText("tailscale", text));
		return true;
	}

	private void copy(String text) {
		if (setClipboard(text)) toast(getString(R.string.copied, text));
	}

	private final ClipboardPanel clipboard = new ClipboardPanel(this, this::currentTextTargets, this::addClipboardFiles, this::showSend);

	private List<Api.Peer> currentTextTargets() {
		List<Api.Peer> selected = new ArrayList<>();
		for (String id : chosen) {
			Api.Peer peer = peers.get(id);
			if (peer != null) selected.add(peer);
		}
		return selected;
	}

	private SendService.Job observedSend;
	private TransferDialog sendDialog;
	private final java.util.function.Consumer<SendService.State> sendObserver = this::onSendState;

	private void showSend(SendService.Job job) {
		if (job == null || isDestroyed() || isFinishing()) return;
		if (observedSend != job) {
			detachSend();
			observedSend = job;
		}
		if (sendDialog == null) sendDialog = new TransferDialog(this, job, this::hideSendDialog);
		job.observe(sendObserver);
		updateSendButton();
	}

	private void hideSendDialog() {
		if (sendDialog != null) sendDialog.dismiss();
		sendDialog = null;
	}

	private void detachSend() {
		if (observedSend != null) observedSend.detach(sendObserver);
		observedSend = null;
		hideSendDialog();
	}

	private void onSendState(SendService.State state) {
		SendService.Job job = observedSend;
		if (job == null) return;
		if (state.finished) {
			clipboard.complete(job, state);
			job.consume();
			observedSend = null;
			SendService.clearResultNotification(this);
			if (sendDialog == null && state.success) toast(state.label);
			else if (sendDialog == null) sendDialog = new TransferDialog(this, job, this::hideSendDialog);
			if (sendDialog != null) sendDialog.render(state);
			updateSendButton();
			refresh();
		} else if (sendDialog != null) sendDialog.render(state);
	}

	private void onSendPressed() {
		if (SendService.busy()) { showSend(SendService.current()); return; }
		List<String> to = currentTargets();
		if (to.isEmpty()) {
			toast(getString(R.string.pick_a_device));
			return;
		}
		if (!pendingUris.isEmpty()) {
			if (dispatch(new ArrayList<>(pendingUris), to)) {
				pendingUris.clear();
				buildSend();
			}
			return;
		}
		launchPicker(to);
	}

	// JSONObject.optString serializes nested arrays/objects, constructing a
	// new JSON string on each comparison. Compare their structured values
	// directly; this is especially important for a large peer list.
	private static boolean sameJson(Object a, Object b) {
		if (a == b) return true;
		if (a instanceof JSONObject && b instanceof JSONObject) {
			JSONObject left = (JSONObject) a, right = (JSONObject) b;
			if (left.length() != right.length()) return false;
			java.util.Iterator<String> keys = left.keys();
			while (keys.hasNext()) {
				String key = keys.next();
				if (!right.has(key) || !sameJson(left.opt(key), right.opt(key))) return false;
			}
			return true;
		}
		if (a instanceof org.json.JSONArray && b instanceof org.json.JSONArray) {
			org.json.JSONArray left = (org.json.JSONArray) a, right = (org.json.JSONArray) b;
			if (left.length() != right.length()) return false;
			for (int i = 0; i < left.length(); i++) if (!sameJson(left.opt(i), right.opt(i))) return false;
			return true;
		}
		return java.util.Objects.equals(a, b);
	}

	private static boolean different(JSONObject a, JSONObject b, String... keys) {
		if (a == null || a == b) return true;
		for (String key : keys) if (!sameJson(a.opt(key), b.opt(key))) return true;
		return false;
	}

	private String targetKey() {
		String account = status == null ? "" : status.optString("account");
		return account.isEmpty() ? null : "targetNodeIds." + account;
	}

	private void saveTargets() {
		defaultTargets = String.join(",", chosen);
		String key = targetKey();
		if (key != null) getPreferences(0).edit().putString(key, defaultTargets).apply();
	}

	private List<String> currentTargets() {
		return new ArrayList<>(chosen);
	}

	private void updateSendButton() {
		if (sendBtn == null) {
			return;
		}
		chosen.retainAll(onlinePeers);
		clipboard.updateLabel();
		if (SendService.busy()) {
			sendBtn.setEnabled(true);
			sendBtn.setTextColor(Theme.primary);
			sendBtn.setBackground(Ui.primaryButton(this, true));
			sendBtn.setText(R.string.send_view_progress);
			android.graphics.drawable.Drawable icon = getResources().getDrawable(R.drawable.ic_send, getTheme()).mutate();
			icon.setBounds(0, 0, dp(19), dp(19));
			icon.setTint(Theme.primary);
			sendBtn.setCompoundDrawables(icon, null, null, null);
			return;
		}
		int n = chosen.size();
		boolean on = signedIn(status) && n > 0;
		boolean hasFiles = !pendingUris.isEmpty();
		sendBtn.setEnabled(on);
		int foreground = on ? Theme.primary : Theme.onSurfaceVariant;
		sendBtn.setTextColor(foreground);
		sendBtn.setBackground(hasFiles ? Ui.primaryButton(this, on) : Ui.groupedRow(this, true, true));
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
			if (result == RESULT_OK && data != null) adoptReceiveResult(data);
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
		if (!dispatch(uris, new ArrayList<>(lastPick))) {
			pendingUris.addAll(uris);
			buildSend();
		}
		lastPick.clear();
	}

	private boolean dispatch(List<Uri> uris, List<String> to) {
		if (SendService.busy()) { showSend(SendService.current()); return false; }
		List<String> targets = new ArrayList<>();
		for (String id : to) if (id != null && !id.isEmpty() && !targets.contains(id)) targets.add(id);
		if (targets.isEmpty() || uris.isEmpty()) {
			toast(getString(R.string.pick_a_device));
			return false;
		}
		SendService.Job job = SendService.files(this, uris, targets, peerList);
		if (job == null) {
			toast(getString(R.string.send_background_unavailable));
			return false;
		}
		showSend(job);
		return true;
	}

	private void addBypassRules(LinearLayout use) {
		action(use, R.drawable.ic_route, getString(R.string.bypass_title),
				getString(R.string.bypass_summary), v -> BypassActivity.openList(this));
	}

	private void buildNetwork(JSONObject st) {
		networkPrefs.removeAllViews();
		if (st == null) {
			// A timed-out, previously verified module can still use its local bypass lane.
			if (tabAvailable(TAB_NETWORK)) addBypassRules(group(networkPrefs, getString(R.string.network_use)));
			note(networkPrefs, getString(pageAvailability == PageAvailability.LOADING
					? R.string.loading : R.string.network_unavailable));
			return;
		}
		LinearLayout use = group(networkPrefs, getString(R.string.network_use));
		View exit = action(use, R.drawable.ic_globe, getString(R.string.network_choose_exit),
				exitNodeLabel(st.optJSONObject("network")), v -> chooseExitNode());
		bind(TAB_NETWORK, st, snapshot -> {
			JSONObject network = snapshot.optJSONObject("network");
			setSubtitle(exit, exitNodeLabel(network));
			setActionAvailable(exit, daemonUp(snapshot) && network != null);
		});
		addToggle(TAB_NETWORK, use, R.drawable.ic_wifi, "exit-node-allow-lan-access", getString(R.string.network_exit_lan),
				getString(R.string.network_exit_lan_sub), st);
		addBypassRules(use);
		addToggle(TAB_NETWORK, use, R.drawable.ic_globe, "accept-dns", getString(R.string.network_accept_dns),
				getString(R.string.network_accept_dns_sub), st);
		addToggle(TAB_NETWORK, use, R.drawable.ic_route, "accept-routes", getString(R.string.t_accept_routes),
				getString(R.string.t_accept_routes_sub), st);
		addToggle(TAB_NETWORK, use, R.drawable.ic_shield, "shields-up", getString(R.string.t_shields_up),
				getString(R.string.t_shields_up_sub), st);

		LinearLayout publish = group(networkPrefs, getString(R.string.network_publish));
		View subnets = action(publish, R.drawable.ic_globe, getString(R.string.network_advertise_routes),
				getString(R.string.network_no_routes), v -> editSubnetRoutes());
		bind(TAB_NETWORK, st, snapshot -> {
			JSONObject network = snapshot.optJSONObject("network");
			String routes = advertisedRoutes(network);
			setSubtitle(subnets, routes.isEmpty() ? getString(R.string.network_no_routes) : routes);
			setActionAvailable(subnets, daemonUp(snapshot) && network != null);
		});
		addToggle(TAB_NETWORK, publish, R.drawable.ic_globe, "advertise-exit-node", getString(R.string.network_advertise_exit),
				getString(R.string.network_advertise_exit_sub), st);
		TextView notice = note(networkPrefs, "");
		bind(TAB_NETWORK, st, snapshot -> setText(notice, getString(daemonUp(snapshot)
				&& snapshot.optJSONObject("network") != null ? R.string.network_approval : R.string.network_unavailable)));
	}

	private static String advertisedRoutes(JSONObject network) {
		JSONArray routes = network == null ? null : network.optJSONArray("advertiseRoutes");
		List<String> values = new ArrayList<>();
		if (routes != null) {
			for (int i = 0; i < routes.length(); i++) {
				String route = routes.optString(i, "");
				if (!route.isEmpty()) values.add(route);
			}
		}
		return android.text.TextUtils.join(", ", values);
	}

	private String exitPeerLabel(JSONObject peer) {
		String id = peer.optString("id");
		String host = peer.optString("host", id);
		String ip = peer.optString("ip");
		return (host.isEmpty() ? id : host) + (ip.isEmpty() ? "" : " · " + ip)
				+ (peer.optBoolean("online") ? "" : " · " + getString(R.string.peer_offline));
	}

	private String exitNodeLabel(JSONObject network) {
		if (network == null) return getString(R.string.network_unavailable);
		String id = network.optString("exitNodeID");
		String ip = network.optString("exitNodeIP");
		String automatic = network.optString("autoExitNode");
		if (!automatic.isEmpty()) return getString(R.string.network_exit_auto, automatic);
		JSONArray nodes = network.optJSONArray("exitNodes");
		if (nodes != null) {
			for (int i = 0; i < nodes.length(); i++) {
				JSONObject p = nodes.optJSONObject(i);
				if (p != null && ((!id.isEmpty() && id.equals(p.optString("id")))
						|| (!ip.isEmpty() && ip.equals(p.optString("ip"))))) return exitPeerLabel(p);
			}
		}
		String configured = id.isEmpty() ? ip : id;
		return configured.isEmpty() ? getString(R.string.network_no_exit)
				: getString(R.string.network_exit_unavailable, configured);
	}

	private void chooseExitNode() {
		if (controlMutation.active() || status == null) return;
		JSONObject network = status.optJSONObject("network");
		if (network == null) return;
		String id = network.optString("exitNodeID");
		String ip = network.optString("exitNodeIP");
		boolean automatic = !network.optString("autoExitNode").isEmpty();
		List<String> ids = new ArrayList<>();
		List<String> labels = new ArrayList<>();
		ids.add("");
		labels.add(getString(R.string.network_no_exit));
		int selected = id.isEmpty() && ip.isEmpty() && !automatic ? 0 : -1;
		JSONArray nodes = network.optJSONArray("exitNodes");
		if (nodes != null) {
			for (int i = 0; i < nodes.length(); i++) {
				JSONObject p = nodes.optJSONObject(i);
				if (p == null || p.optString("id").isEmpty()) continue;
				if (!automatic && (id.equals(p.optString("id"))
						|| (!ip.isEmpty() && ip.equals(p.optString("ip"))))) selected = ids.size();
				ids.add(p.optString("id"));
				labels.add(exitPeerLabel(p));
			}
		}
		final int current = selected;
		Sheet.choice(this, getString(R.string.network_choose_exit), labels.toArray(new String[0]), selected, which -> {
			if (which != current && !isFinishing() && !isDestroyed())
				applyPref("exit-node", ids.get(which), getString(R.string.network_choose_exit));
		});
	}

	private void editSubnetRoutes() {
		if (controlMutation.active() || status == null) return;
		JSONObject network = status.optJSONObject("network");
		if (network == null) return;
		android.widget.EditText input = new android.widget.EditText(this);
		input.setTextColor(Theme.text);
		input.setHintTextColor(Theme.hint);
		input.setTextSize(15f);
		input.setPadding(dp(14), dp(9), dp(14), dp(9));
		input.setBackground(Ui.fieldBg(this));
		input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
				| android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
		input.setSingleLine(true);
		input.setHint("192.168.1.0/24, 10.0.0.0/8");
		input.setContentDescription(getString(R.string.network_advertise_routes));
		input.setText(advertisedRoutes(network));
		Sheet.bottom(this).title(getString(R.string.network_advertise_routes))
				.subtitle(getString(R.string.network_routes_help))
				.add(input).primary(getString(R.string.bypass_save), () ->
						applyPref("advertise-routes", input.getText().toString().trim(),
								getString(R.string.network_advertise_routes)))
				.secondary(getString(android.R.string.cancel)).show();
	}

	private void buildSettings(JSONObject st) {
		pSettings.removeAllViews();
		pSettings.addView(Ui.pageTitle(this, R.string.nav_settings));
		LinearLayout c2 = group(pSettings, getString(R.string.services));
		addToggle(TAB_SETTINGS, c2, R.drawable.ic_terminal, "run-ssh", getString(R.string.t_ssh),
				getString(R.string.t_ssh_sub), st);
		addWirelessAdb(c2, st);
		addToggle(TAB_SETTINGS, c2, R.drawable.ic_globe, "run-webclient", getString(R.string.t_webclient),
				getString(R.string.t_webclient_sub), st);

		buildTaildropSettings(st);
		buildTaildriveSettings();

		// Appearance sits last on purpose: it is the group someone goes
		// looking for once, not the one they came to this tab for.
		LinearLayout ap = group(pSettings, getString(R.string.appearance));
		action(ap, R.drawable.ic_palette, getString(R.string.theme_mode),
				themeLabels()[selectedTheme()], v -> chooseTheme());
		action(ap, R.drawable.ic_globe, getString(R.string.app_language),
				languageLabels()[AppLanguage.selected(this)], v -> chooseLanguage());
		boolean dark = Theme.darkNow(this);
		Ui.Toggle black = addSwitch(ap, R.drawable.ic_moon, getString(R.string.amoled),
				dark ? getString(R.string.amoled_sub) : getString(R.string.amoled_needs_dark),
				dark && Theme.amoled(this), on -> {
					Theme.applyAmoled(this, on);
					styleChrome();
				});
		setRowEnabled(black, dark, dark);
		TextView offline = note(pSettings, getString(R.string.daemon_stopped_note));
		bind(TAB_SETTINGS, st, snapshot -> offline.setVisibility(daemonUp(snapshot) ? View.GONE : View.VISIBLE));
	}

	private String[] languageLabels() {
		return new String[] { getString(R.string.app_language_system),
				getString(R.string.app_language_chinese), getString(R.string.app_language_english) };
	}

	private void chooseLanguage() {
		Sheet.choice(this, getString(R.string.app_language), languageLabels(),
				AppLanguage.selected(this), choice -> {
					if (!isFinishing() && !isDestroyed()) {
						AppLanguage.select(this, choice);
					}
				});
	}

	private static final int[] THEME_MODES = { Theme.MODE_SYSTEM, Theme.MODE_LIGHT, Theme.MODE_DARK };

	private String[] themeLabels() {
		return new String[] { getString(R.string.theme_system),
				getString(R.string.theme_light), getString(R.string.theme_dark) };
	}

	private int selectedTheme() {
		int mode = Theme.mode(this);
		for (int i = 0; i < THEME_MODES.length; i++) {
			if (THEME_MODES[i] == mode) return i;
		}
		return 0;
	}

	private void chooseTheme() {
		Sheet.choice(this, getString(R.string.theme_mode), themeLabels(),
				selectedTheme(), choice -> {
					if (!isFinishing() && !isDestroyed() && Theme.mode(this) != THEME_MODES[choice]) {
						Theme.setMode(this, THEME_MODES[choice]);
						recreate();
					}
				});
	}

	private void addToggle(int tab, LinearLayout g, int icon, String key, String label,
			String desc, JSONObject initial) {
		JSONObject flags = initial.optJSONObject("prefs");
		Ui.Toggle sw = addSwitch(g, icon, label, desc, flags != null && flags.optBoolean(key),
				checked -> applyPref(key, String.valueOf(checked), label));
		bind(tab, initial, snapshot -> {
			JSONObject prefs = snapshot.optJSONObject("prefs");
			boolean online = daemonUp(snapshot) && (tab != TAB_NETWORK || snapshot.optJSONObject("network") != null);
			sw.setChecked(controlMutation.shown(key, prefs != null && prefs.optBoolean(key)));
			setSubtitle((View) sw.getParent(), online ? desc : desc + "  ·  " + getString(R.string.needs_daemon));
			setRowEnabled(sw, online && !controlMutation.active(), online);
		});
	}

	/** Pending writes lock inputs without fading every control on the page. */
	private void setRowEnabled(Ui.Toggle sw, boolean enabled, boolean available) {
		sw.setEnabled(enabled);
		View row = sw.getParent() instanceof View ? (View) sw.getParent() : null;
		if (row != null) {
			row.setEnabled(enabled);
			row.setAlpha(available ? 1f : 0.52f);
		}
	}

	private void setActionAvailable(View row, boolean available) {
		row.setEnabled(available && !controlMutation.active());
		row.setAlpha(available ? 1f : 0.52f);
	}

	private static void setText(TextView view, String text) {
		if (view != null && !android.text.TextUtils.equals(view.getText(), text)) view.setText(text);
	}

	private static void setSubtitle(View row, String text) {
		TextView sub = row.findViewById(R.id.rowSub);
		if (sub == null) return;
		setText(sub, text);
		sub.setVisibility(text == null || text.isEmpty() ? View.GONE : View.VISIBLE);
	}

	private void acceptControlStatus(JSONObject st) {
		controlMutation.clear();
		if (resumed) monitor.commandChanged(st);
		else render(st);
		syncControls();
	}

	private void rejectControl(Exception error) {
		controlMutation.clear();
		syncControls();
		toast(error instanceof Root.Denied ? getString(R.string.need_root_short)
				: getString(R.string.failed, errorText(error)));
		refresh();
	}

	private void applyPref(String key, String value, String label) {
		Boolean requested = "true".equals(value) ? Boolean.TRUE : "false".equals(value) ? Boolean.FALSE : null;
		if (status == null || !daemonUp(status) || !controlMutation.begin(key, requested)) {
			syncControls();
			return;
		}
		syncControls();
		new Thread(() -> {
			try {
				JSONObject st = Api.set(key, value);
				ui.post(() -> {
					if (isDestroyed() || isFinishing()) return;
					acceptControlStatus(st);
					int message = "exit-node".equals(key) || "advertise-routes".equals(key)
							? R.string.network_pref_saved : Boolean.parseBoolean(value)
							? R.string.turned_on : R.string.turned_off;
					toast(getString(message, label));
				});
			} catch (Exception e) {
				ui.post(() -> {
					if (!isDestroyed() && !isFinishing()) rejectControl(e);
				});
			}
		}, "tailnova-preference").start();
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
		else if (m.startsWith("set: invalid routes")) id = R.string.network_routes_invalid;
		else if (m.equals("set: invalid exit node")) id = R.string.network_exit_invalid;
		else if (m.equals("set: exit node conflict")) id = R.string.network_exit_conflict;
		else if (m.startsWith("invalid peer:")) id = R.string.err_peer;
		else if (m.startsWith("send: no such file:")) id = R.string.err_file;
		else if (m.equals("logout failed")) id = R.string.err_logout;
		else if (m.startsWith("the updater did not report")) id = R.string.err_update;
		else if (m.equals("unpublished")) id = R.string.p1_unpublished;
		else if (m.equals("feed-invalid")) id = R.string.p1_feed_invalid;
		else if (m.equals("feed-unreachable")) id = R.string.p1_feed_unreachable;
		else if (m.equals("download-failed")) id = R.string.p1_download_failed;
		else if (m.equals("checksum-failed")) id = R.string.p1_checksum_failed;
		else if (m.equals("update-busy")) id = R.string.p1_update_busy;
		else if (m.equals("rollback-failed")) id = R.string.p1_rollback_failed;
		else if (m.equals("rolled-back")) id = R.string.p1_rolled_back;
		else if (m.equals("failed-update")) id = R.string.p1_failed_update;
		if (id == 0) return m;
		return getString(id);
	}

	private void buildSystem(JSONObject st) {
		pSystem.removeAllViews();
		pSystem.addView(Ui.pageTitle(this, R.string.nav_system));
		updateRow = null;
		updateTitle = null;
		updateSub = null;

		systemHero(st);

		// The daemon lives with the rest of the system controls. It used to
		// be repeated on the Send screen as well, which put two Start/Stop
		// switches in front of the one thing Send is for.
		LinearLayout d = group(pSystem, getString(R.string.services));
		Ui.Toggle serviceSwitch = addSwitch(d, R.drawable.ic_power, getString(R.string.service),
				getString(R.string.service_sub), daemonUp(st) || daemonStarting(st),
				on -> service(on ? "start" : "stop"));
		bind(TAB_SYSTEM, st, snapshot -> {
			serviceSwitch.setChecked(controlMutation.shown("service", daemonUp(snapshot) || daemonStarting(snapshot)));
			setRowEnabled(serviceSwitch, !controlMutation.active(), true);
		});
		View restart = action(d, R.drawable.ic_refresh, getString(R.string.restart), null, v -> service("restart"));
		bind(TAB_SYSTEM, st, snapshot -> setActionAvailable(restart, true));

		LinearLayout a1 = group(pSystem, getString(R.string.account));
		TextView account = value(a1, R.drawable.ic_person, getString(R.string.tailnet), "");
		bind(TAB_SYSTEM, st, snapshot -> {
			String name = tailnetName(snapshot);
			setText(account, name.isEmpty() ? getString(R.string.not_signed_in) : name);
		});
		action(a1, R.drawable.ic_globe, getString(R.string.console), null, v -> open(CONSOLE_URL));
		action(a1, R.drawable.ic_globe, getString(R.string.dns_open_console), null, v -> open(DNS_CONSOLE_URL));
		View sign = action(a1, R.drawable.ic_logout, "", null, v -> {
			if (status != null && tailnetName(status).isEmpty()) doLogin(); else confirmSignOut();
		});
		bind(TAB_SYSTEM, st, snapshot -> setText(sign.findViewById(R.id.rowTitle),
				getString(tailnetName(snapshot).isEmpty() ? R.string.sign_in : R.string.sign_out)));

		LinearLayout u = group(pSystem, getString(R.string.software));
		TextView module = value(u, R.drawable.ic_settings, getString(R.string.module_version), "");
		TextView version = value(u, R.drawable.ic_terminal, getString(R.string.tailscaled_version), "");
		bind(TAB_SYSTEM, st, snapshot -> {
			setText(module, snapshot.optString("module", "—"));
			setText(version, snapshot.optString("version", "—"));
		});
		updateRow = action(u, R.drawable.ic_download, getString(R.string.check_updates),
				getString(R.string.update_check_hint), v -> updateNow());
		updateTitle = updateRow.findViewById(R.id.rowTitle);
		updateSub = updateRow.findViewById(R.id.rowSub);
		bind(TAB_SYSTEM, st, snapshot -> paintUpdateRow());
		action(u, R.drawable.ic_globe, getString(R.string.github_link), null, v -> open(GITHUB_URL));
	}

	private static String tailnetName(JSONObject st) {
		JSONObject tailnet = st == null ? null : st.optJSONObject("tailnet");
		return tailnet == null ? "" : tailnet.optString("name", "");
	}

	private void buildTaildropSettings(JSONObject st) {
		// Taildrop gets its own group: the receive folder is a real setting,
		// not a footnote under software updates. Everything here is about
		// where arriving files go and how to get to them.
		LinearLayout td = group(pSettings, getString(R.string.taildrop_group));
		View folder = action(td, R.drawable.ic_folder, getString(R.string.receive_folder),
				getString(R.string.receive_folder_sub, Store.receiveLabel(this)), v -> showReceiveFolderSheet());
		bind(TAB_SETTINGS, st, snapshot -> setSubtitle(folder,
				getString(R.string.receive_folder_sub, Store.receiveLabel(this))));
		action(td, R.drawable.ic_send, getString(R.string.receive_open),
				getString(R.string.taildrop_folder_sub),
				v -> openTaildropFolder());
		View viewer = action(td, R.drawable.ic_list, getString(R.string.folder_open_with),
				ReceiveFolderOpener.label(this), v -> chooseFolderViewer());
		bind(TAB_SETTINGS, st, snapshot -> setSubtitle(viewer, ReceiveFolderOpener.label(this)));
	}

	private void buildTaildriveSettings() {
		LinearLayout drive = group(pSettings, getString(R.string.taildrive_group));
		// Quad100's WebDAV endpoint is provided by the Tailscale daemon itself.
		// A file manager talks to it directly; the APK never accesses the files.
		copyRow(drive, R.drawable.ic_folder, getString(R.string.drive_copy_link),
				"http://100.100.100.100:8080/", true);
		note(pSettings, getString(R.string.drive_material_files));
	}

	private void chooseFolderViewer() {
		Map<String, String> apps = ReceiveFolderOpener.choices(this);
		List<String> keys = new ArrayList<>(apps.keySet());
		int checked = keys.indexOf(Store.folderViewer(this));
		Sheet.choice(this, getString(R.string.folder_open_with), apps.values().toArray(new String[0]), checked, choice -> {
			if (isFinishing() || isDestroyed()) return;
			Store.setFolderViewer(this, keys.get(choice));
			dirty[TAB_SETTINGS] = true;
			buildTab(TAB_SETTINGS);
		});
	}

	private void addWirelessAdb(LinearLayout services, JSONObject st) {
		Ui.Toggle sw = addSwitch(services, R.drawable.ic_wifi, getString(R.string.wireless_adb_switch),
				"", Api.adbWirelessOn(st), this::setWirelessAdb);
		bind(TAB_SETTINGS, st, snapshot -> {
			boolean on = Api.adbWirelessOn(snapshot);
			boolean shown = controlMutation.shown("adb", on);
			String ip = tsAddress(snapshot, false);
			String address = on && !ip.isEmpty() ? ip + ":" + snapshot.optString("adbPort").trim() : "";
			sw.setChecked(shown);
			setSubtitle((View) sw.getParent(), address);
			setRowEnabled(sw, !controlMutation.active(), true);
		});
	}

	private void paintUpdateRow() {
		if (updateRow == null || updateTitle == null) {
			return;
		}
		boolean has = !latestVersion.isEmpty();
		setText(updateTitle, has ? getString(R.string.install_update, latestVersion)
				: getString(R.string.check_updates));
		if (updateSub != null) {
			setText(updateSub, has
					? getString(R.string.update_available, latestVersion)
					: getString(R.string.update_check_hint));
		}
	}

	private void service(String action) {
		Boolean requested = "start".equals(action) ? Boolean.TRUE : "stop".equals(action) ? Boolean.FALSE : null;
		if (status == null || !controlMutation.begin("service", requested)) { syncControls(); return; }
		syncControls();
		new Thread(() -> {
			try {
				JSONObject st = Api.service(action);
				ui.post(() -> {
					if (isDestroyed() || isFinishing()) return;
					acceptControlStatus(st);
					toast(getString(R.string.done));
				});
			} catch (Exception e) {
				ui.post(() -> {
					if (!isDestroyed() && !isFinishing()) rejectControl(e);
				});
			}
		}, "tailnova-service").start();
	}

	private void updateNow() {
		toast(getString(R.string.checking));
		new Thread(() -> {
			try {
				final JSONObject res = Api.update();
				final String cur = res.optString("current", "?");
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

	private TextView chip(CharSequence label) {
		TextView b = Ui.label(this, label, 13f, Theme.onSecondaryContainer);
		b.setTypeface(null, android.graphics.Typeface.BOLD);
		b.setGravity(Gravity.CENTER);
		b.setMinHeight(dp(38));
		b.setPadding(dp(16), dp(9), dp(16), dp(9));
		b.setBackground(Ui.textButton(this));
		b.setClickable(true);
		b.setFocusable(true);
		Ui.pressable(b);
		return b;
	}

	private void doLogin() {
		toast(getString(R.string.working));
		new Thread(() -> {
			try {
				final JSONObject r = Api.login();
				ui.post(() -> {
					if (r.optBoolean("alreadyLoggedIn", false)) {
						toast(getString(R.string.already_signed_in));
						refresh();
						return;
					}
					String url = r.optString("url", "");
					if (url.isEmpty()) {
						Sheet.info(this, getString(R.string.sign_in), getString(R.string.no_login_url));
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

	private void setWirelessAdb(boolean on) {
		if (status == null || !controlMutation.begin("adb", on)) { syncControls(); return; }
		syncControls();
		new Thread(() -> {
			try {
				Api.adbWireless(on);
				JSONObject st = Api.parseObject(Api.statusDocument());
				ui.post(() -> {
					if (isDestroyed() || isFinishing()) return;
					acceptControlStatus(st);
					String command = null;
					if (Api.adbWirelessOn(st)) {
						String ip = tsAddress(st, false);
						if (!ip.isEmpty()) {
							String candidate = "adb connect " + ip + ":" + st.optString("adbPort").trim();
							if (setClipboard(candidate)) command = candidate;
						}
					}
					toast(command != null ? getString(R.string.copied, command)
							: getString(Api.adbWirelessOn(st) ? R.string.wireless_adb_on_toast : R.string.wireless_adb_off_toast));
				});
			} catch (Exception e) {
				ui.post(() -> {
					if (!isDestroyed() && !isFinishing()) rejectControl(e);
				});
			}
		}, "tailnova-adb").start();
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
				getString(R.string.sign_out), () -> {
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
				TextView tail = Ui.label(this, trailing, 13f, Theme.text2);
				tail.setSingleLine(true);
				tail.setEllipsize(android.text.TextUtils.TruncateAt.END);
				tail.setMaxWidth(getResources().getDisplayMetrics().widthPixels / 2);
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

	private TextView value(LinearLayout g, String label, String v) {
		return value(g, 0, label, v);
	}

	private TextView value(LinearLayout g, int icon, String label, String v) {
		LinearLayout row = row();

		if (icon != 0) {
			row.addView(Ui.settingsIcon(this, icon), settingsIconParams());
		}

		TextView l = Ui.label(this, label, 16f, Theme.text);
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
		copyRow(g, icon, label, v, false);
	}

	private void copyRow(LinearLayout g, int icon, String label, String v, boolean stacked) {
		LinearLayout row = row();
		row.setBackground(Ui.press(this, 0f));
		row.setClickable(true);
		row.setOnClickListener(x -> copy(v));
		Ui.pressable(row);

		if (icon != 0) {
			row.addView(Ui.settingsIcon(this, icon), settingsIconParams());
		}

		TextView l = Ui.label(this, label, 16f, Theme.text);
		l.setMaxLines(2);
		TextView val = Ui.label(this, v, 13.5f, Theme.text2);
		if (stacked) {
			LinearLayout labels = col();
			labels.addView(l);
			val.setPadding(0, dp(3), 0, 0);
			val.setTextDirection(View.TEXT_DIRECTION_LTR);
			labels.addView(val);
			row.addView(labels, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
		} else {
			row.addView(l, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
			val.setMaxWidth(getResources().getDisplayMetrics().widthPixels * 2 / 5);
			val.setSingleLine(true);
			val.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
			row.addView(val);
		}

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
		LinearLayout row = row();

		if (icon != 0) {
			row.addView(Ui.settingsIcon(this, icon), settingsIconParams());
		}

		LinearLayout col = col();
		TextView t = Ui.label(this, title, 16f, Theme.text);
		t.setId(R.id.rowTitle);
		t.setMaxLines(2);
		t.setEllipsize(android.text.TextUtils.TruncateAt.END);
		col.addView(t);

		if (sub != null && !sub.isEmpty()) {
			TextView s = Ui.label(this, sub, 13f, Theme.text2);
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
			row.setBackground(Ui.press(this, 0f));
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
		LinearLayout row = row();

		if (icon != 0) {
			row.addView(Ui.settingsIcon(this, icon), settingsIconParams());
		}

		LinearLayout col = col();

		TextView t = Ui.label(this, title, 16f, Theme.text);
		t.setId(R.id.rowTitle);
		col.addView(t);

		TextView subtitle = Ui.label(this, sub == null ? "" : sub, 13f, Theme.text2);
		subtitle.setId(R.id.rowSub);
		subtitle.setPadding(0, dp(3), 0, 0);
		subtitle.setMaxLines(3);
		subtitle.setLineSpacing(dp(2), 1f);
		subtitle.setVisibility(sub == null || sub.isEmpty() ? View.GONE : View.VISIBLE);
		col.addView(subtitle);
		row.addView(col, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

		Ui.Toggle sw = Ui.toggle(this, on);
		row.addView(sw);

		if (l != null) {
			sw.setOnCheckedChangeListener(l::on);
			row.setBackground(Ui.press(this, 0f));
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

	private LinearLayout.LayoutParams settingsIconParams() {
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(24), dp(24));
		lp.setMarginEnd(dp(12));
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
		row.setPadding(dp(16), dp(9), dp(16), dp(9));
		row.setMinimumHeight(dp(52));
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

	private TextView note(LinearLayout parent, String text) {
		TextView t = Ui.label(this, text, 13f, Theme.hint);
		t.setLineSpacing(dp(4), 1f);
		t.setPadding(dp(6), dp(16), dp(6), 0);
		parent.addView(t);
		return t;
	}

	private void toast(String msg) {
		Snack.show(this, msg);
	}

	private int dp(int v) {
		return (int) (v * getResources().getDisplayMetrics().density);
	}
}
