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

	private static final int TAB_SEND = 0;
	static final int TAB_NETWORK = 1;
	static final int TAB_SETTINGS = 2;
	static final int TAB_SYSTEM = 3;
	private static final int TAB_COUNT = 4;
	private static final String STATE_TAB = "mainTab";
	private static final String[] TAB_KEYS = { "send", "network", "settings", "system" };
	private static final int REQ_PICK = 1001;
	/** SAF tree picker for the Taildrop receive folder. */
	private static final int REQ_TREE = 1002;

	final Handler ui = new Handler(Looper.getMainLooper());

	private final StatusMonitor monitor = new StatusMonitor(ui, new StatusMonitor.Listener() {
		@Override public void updated(JSONObject st) {
			render(st);

		}
		@Override public void failed(Exception error) {
			renderOffline(error);
		}
	});

	/** Stable owner:node identity -> peer; addresses and names are not identity. */
	private Map<String, Api.Peer> peers = java.util.Collections.emptyMap();
	/** The same peers, parsed once per status document. */
	private List<Api.Peer> peerList = new ArrayList<>();
	/** peers ticked as send targets. */
	private final Set<String> chosen = new LinkedHashSet<>();

	private TextView statusView;
	private View dotView;

	private LinearLayout pSend, sendFooter;
	LinearLayout pNetwork;
	final ControlMutation controlMutation = new ControlMutation();
	private final List<java.util.function.Consumer<JSONObject>> networkBindings = new ArrayList<>();
	private final List<java.util.function.Consumer<JSONObject>> settingsBindings = new ArrayList<>();
	private final List<java.util.function.Consumer<JSONObject>> systemBindings = new ArrayList<>();
	LinearLayout pSettings;
	LinearLayout pSystem;
	private final View[] navs = new View[TAB_COUNT];
	private int currentTab = TAB_SEND;

	final NetworkPage networkPage = new NetworkPage(this);
	private final SettingsPage settingsPage = new SettingsPage(this);
	private final SystemPage systemPage = new SystemPage(this);

	JSONObject status;
	PageAvailability pageAvailability = PageAvailability.LOADING;
	private int pendingRestoredTab = TAB_SEND;
	/** Which tab bodies are stale. Only the visible one is rebuilt. */
	private final boolean[] dirty = new boolean[TAB_COUNT];
	private final boolean[] built = new boolean[TAB_COUNT];
	private final View[] pages = new View[TAB_COUNT];
	private PageHost pageHost;
	private FloatingNavHost navBar;
	private int styledTab = -1;
	private long pageMotionUntil;
	private boolean resumed, openInbox;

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

	private static final class Draft {
		final List<Uri> uris = new ArrayList<>();
		SendCancellation images = new SendCancellation();
		java.lang.ref.WeakReference<MainActivity> owner = new java.lang.ref.WeakReference<>(null);
		boolean closed, busy;
		String text;
	}
	private Draft draft = new Draft();
	private List<Uri> pendingUris = draft.uris;
	private boolean retainedDraft, draftTransferred;
	/** Destinations of the in-flight picker, handed straight to dispatch. */
	private final List<String> lastPick = new ArrayList<>();
	private String selectionAccount = "", lastPickAccount = "", lastPickSession = "";

	private PullRefresh pullRefresh;

	@Override
	protected void attachBaseContext(android.content.Context base) {
		super.attachBaseContext(AppLanguage.localized(base));
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		Object retained = getLastNonConfigurationInstance();
		if (retained instanceof Draft) {
			draft = (Draft) retained; pendingUris = draft.uris; retainedDraft = true;
			clipboard.restoreDraft(draft.text);
		}
		draft.owner = new java.lang.ref.WeakReference<>(this);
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
		list.setAdapter(sendPage.peerAdapter);
		pNetwork = findViewById(R.id.pNetwork);
		networkPage.build(null);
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
			Stage.discardInput(getApplicationContext(), uri);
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
	}

	@Override
	protected void onSaveInstanceState(android.os.Bundle out) {
		super.onSaveInstanceState(out);
		ArrayList<String> staged = new ArrayList<>();
		for (Uri u : pendingUris) {
			staged.add(u.toString());
		}
		out.putStringArrayList("pending", staged);
		out.putStringArrayList("pickPeerKeys", new ArrayList<>(lastPick));
		out.putString("pickAccount", lastPickAccount);
		out.putString("pickSession", lastPickSession);
		out.putBoolean("openInbox", openInbox);
		out.putString(STATE_TAB, TAB_KEYS[pendingRestoredTab != TAB_SEND ? pendingRestoredTab : currentTab]);
	}

	@Override
	protected void onRestoreInstanceState(android.os.Bundle in) {
		super.onRestoreInstanceState(in);
		openInbox = in.getBoolean("openInbox");
		ArrayList<String> staged = in.getStringArrayList("pending");
		if (!retainedDraft && staged != null) {
			for (String s : staged) {
				try {
					Uri uri = Uri.parse(s);
					if ("content".equals(uri.getScheme()) || Stage.restoreImage(getApplicationContext(), uri)) {
						if (!appendPending(java.util.Collections.singletonList(uri))) Stage.discardInput(getApplicationContext(), uri);
					}
				} catch (Exception ignored) {
				}
			}
		}
		ArrayList<String> pick = in.getStringArrayList("pickPeerKeys");
		lastPickAccount = in.getString("pickAccount", "");
		lastPickSession = in.getString("pickSession", "");
		if (pick != null && !pick.isEmpty()) {
			lastPick.clear();
			lastPick.addAll(pick);
		}
	}

	@Override
	protected void onResume() {
		super.onResume();
		resumed = true;
		SendService.observeChanges(clipboardObserver);
		sendPage.refreshNotificationHint();
		clipboard.reconcile();
		schedulePagePreparation();
		monitor.start();
	}

	@Override
	protected void onPause() {
		super.onPause();
		resumed = false;
		if (pullRefresh != null) pullRefresh.reset();
		SendService.detachChanges(clipboardObserver);
		ui.removeCallbacks(preparePage);
		monitor.stop();
	}

	@Override
	protected void onDestroy() {
		super.onDestroy();
		if (draft.owner.get() == this) draft.owner.clear();
		if (pullRefresh != null) pullRefresh.reset();
		SendService.detachChanges(clipboardObserver);
		if (!isChangingConfigurations() && !draftTransferred) { draft.closed = true; draft.images.request(); releasePending(); }
		ui.removeCallbacksAndMessages(null);
	}

	private void captureShare(android.content.Intent in) {
		if (in == null || in.getAction() == null) {
			return;
		}
		String a = in.getAction();
		if ("com.aisyle.tailnova.OPEN_INBOX".equals(a)) { openInbox = true; in.setAction(null); if (resumed) refresh(); return; }
		if (android.content.Intent.ACTION_SEND.equals(a)) {
			Uri u = sharedStream(in);
			if (u != null && "content".equals(u.getScheme())) {
				appendPending(java.util.Collections.singletonList(u));
			} else {
				addSharedText(in.getStringExtra(android.content.Intent.EXTRA_TEXT));
			}
		} else if (android.content.Intent.ACTION_SEND_MULTIPLE.equals(a)) {
			ArrayList<?> list = sharedStreams(in);
			if (list != null) {
				List<Uri> incoming = new ArrayList<>();
				for (Object item : list) {
					if (item instanceof Uri && "content".equals(((Uri) item).getScheme())) incoming.add((Uri) item);
				}
				if (!incoming.isEmpty()) appendPending(incoming);
			}
			addSharedText(in.getStringExtra(android.content.Intent.EXTRA_TEXT));
		} else return;
		if (!pendingUris.isEmpty()) {
			dirty[TAB_SEND] = true;
			if (status != null) buildVisible();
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

	private boolean appendPending(List<Uri> incoming) {
		List<Uri> combined = new ArrayList<>(pendingUris);
		combined.addAll(incoming);
		if (!SendService.validFileInputs(combined)) {
			toast(getString(R.string.send_file_limit)); return false;
		}
		pendingUris.clear();
		pendingUris.addAll(new LinkedHashSet<>(combined));
		return true;
	}

	@Override public Object onRetainNonConfigurationInstance() {
		draftTransferred = true;
		draft.text = clipboard.draftText();
		return draft;
	}

	private void addClipboardFiles(List<Uri> uris, boolean image) {
		if (!image) {
			appendPending(uris);
			sendPage.updateFiles();
			return;
		}
		if (draft.busy || !SendService.validFileInputs(uris)) {
			toast(getString(R.string.send_queue_full)); return;
		}
		draft.busy = true; draft.images = new SendCancellation();
		captureImages(getApplicationContext(), draft, new ArrayList<>(new LinkedHashSet<>(uris)));
	}

	// This worker owns only application context and retained draft state.
	// Rotation cannot lose its image or let a destroyed Activity erase it.
	private static void captureImages(android.content.Context app, Draft draft, List<Uri> uris) {
		Handler main = new Handler(Looper.getMainLooper());
		new Thread(() -> {
			try {
				for (Uri uri : uris) {
					draft.images.check();
					java.io.File file = Stage.image(app, uri, draft.images);
					main.post(() -> {
						Uri staged = Uri.fromFile(file);
						List<Uri> combined = new ArrayList<>(draft.uris); combined.add(staged);
						if (draft.closed || !SendService.validFileInputs(combined)) Stage.discard(file);
						else draft.uris.add(staged);
						MainActivity owner = draft.owner.get();
						if (owner != null && !owner.isDestroyed()) owner.sendPage.updateFiles();
					});
				}
			} catch (Exception error) {
				main.post(() -> {
					MainActivity owner = draft.owner.get();
					if (owner != null && !owner.isDestroyed()) owner.toast(owner.getString(R.string.send_no_files));
				});
			} finally {
				main.post(() -> draft.busy = false);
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
	void styleChrome() {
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


	void openTaildropFolder() {
		if (Store.receivePath().isEmpty()) { toast(getString(R.string.folder_unavailable)); return; }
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
		toast(Store.folderViewer(this).isEmpty() ? Store.receivePath()
				: getString(R.string.folder_unavailable));
	}

	/** The receive folder, explained and changeable in one small sheet. */
	void showReceiveFolderSheet() {
		Sheet s = Sheet.bottom(this)
				.title(getString(R.string.receive_folder_title))
				.message(getString(R.string.receive_folder_body) + "\n\n"
						+ Store.receivePath(), true);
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
		String path = Store.treePath(tree);
		if (path == null) { toast(getString(R.string.receive_folder_bad)); return; }
		writeReceiveDir(path, tree, data.getFlags(), false);
	}

	private void resetReceiveFolder() {
		writeReceiveDir(Store.defaultDir().getAbsolutePath(), null, 0, true);
	}

	private void writeReceiveDir(String path, Uri tree, int flags, boolean reset) {
		new Thread(() -> {
			try {
				Store.setReceive(getApplicationContext(), path, tree, flags);
				JSONObject confirmed = Api.status();
				ui.post(() -> {
					if (isDestroyed()) return;
					monitor.commandChanged(confirmed);
					toast(reset ? getString(R.string.receive_folder_reset_done)
							: getString(R.string.receive_folder_changed, Store.receiveLabel(this)));
				});
			} catch (Exception error) {
				ui.post(() -> toast(getString(R.string.receive_folder_failed, errorText(error))));
			}
		}, "tailnova-receive-dir").start();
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
	boolean tabAvailable(int index) {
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
		JSONObject old = status;
		status = st;
		Store.observeReceive(getApplicationContext(), st.optString("receiveDir"));
		if (openInbox && resumed && !Store.receivePath().isEmpty()) { openInbox = false; openTaildropFolder(); }
		if (pageAvailability != PageAvailability.READY) {
			pSend.setGravity(Gravity.NO_GRAVITY);
			pageAvailability = PageAvailability.READY;
			updateNavigation();
		}
		boolean daemonChanged = different(old, st, "daemon", "backend");
		boolean selfChanged = different(old, st, "self");
		if (daemonChanged || selfChanged) applyHeader(st);

		String account = st.optString("account");
		boolean accountChanged = ClipRequest.validKey(account) && !account.equals(selectionAccount);
		if (accountChanged) {
			// Only change the live selection. Old account preferences remain
			// untouched, including targets temporarily absent or offline.
			selectionAccount = account;
			chosen.clear();
			String saved = getPreferences(0).getString("targetPeerKeys." + account, "");
			for (String key : saved.split(",")) {
				if (chosen.size() >= SendQueue.MAX_RECIPIENTS) break;
				if (ClipRequest.validKey(key) && !account.equals(key)) chosen.add(key);
			}
		}

		boolean changed = old == null || accountChanged || !sameJson(old.opt("peers"), st.opt("peers"));
		if (changed) indexPeers(st);
		dirty[TAB_SEND] |= changed || different(old, st, "daemon", "session") || signedIn(old) != signedIn(st);
		boolean controlsChanged = daemonChanged || different(old, st, "prefs", "account", "session");
		boolean networkChanged = different(old, st, "network", "exitNode");
		dirty[TAB_NETWORK] |= controlsChanged || networkChanged;
		dirty[TAB_SETTINGS] |= controlsChanged || selfChanged || different(old, st, "adbPort", "networkCapabilities", "receiveDir");
		dirty[TAB_SYSTEM] |= selfChanged || networkChanged || different(old, st, "daemon", "module", "version", "latest", "available", "installable", "installAfter", "tailnet");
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
			Api.Peer previous = peers.get(peer.key);
			if (peer.sameAs(previous)) peerList.set(i, previous);
		}
		peers = Api.peerIndex(peerList);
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

	void bind(int tab, JSONObject initial, java.util.function.Consumer<JSONObject> binding) {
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
		if (tab == TAB_SEND) sendPage.build();
		else if (built[tab]) bindPage(tab, status);
		else {
			bindings(tab).clear();
			switch (tab) {
				case TAB_NETWORK: networkPage.build(status); break;
				case TAB_SETTINGS: settingsPage.build(status); break;
				case TAB_SYSTEM: systemPage.build(status); break;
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

	void refresh() { monitor.refresh(); }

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
		Store.observeReceive("");
		ui.removeCallbacks(preparePage);
		Arrays.fill(built, false);
		networkBindings.clear();
		settingsBindings.clear();
		systemBindings.clear();
		updateNavigation();
		if (!tabAvailable(currentTab)) tab(TAB_SEND, false);
		pSend.removeAllViews();
		sendFooter.removeAllViews();
		sendPage.detach();
		networkPage.build(null);
		pSettings.removeAllViews();
		pSystem.removeAllViews();
		systemPage.detach();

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

	static boolean daemonUp(JSONObject st) {
		return st != null && "running".equals(st.optString("daemon", ""));
	}

	static boolean daemonStarting(JSONObject st) {
		return st != null && "starting".equals(st.optString("daemon", ""));
	}

	private static boolean signedIn(JSONObject st) {
		return st != null && "Running".equals(st.optString("backend", ""));
	}


	private final SendPage sendPage = new SendPage();

	private final class SendPage {
		void detach() {
			headerCard = -1;
			content = pending = null;
			pendingCount = null;
			peerAdapter.submit(java.util.Collections.emptyList());
			sendBtn = missingBtn = notificationHint = null;
		}

		private final PeerAdapter peerAdapter = new PeerAdapter();
		private int headerCard = -1;
		private boolean empty;
		private LinearLayout content, pending;
		private TextView pendingCount;
		private int buttonIcon;
		private boolean footerSignedIn;
		private TextView sendBtn, missingBtn, notificationHint;

		private void refreshNotificationHint() {
			if (notificationHint == null) return;
			android.app.NotificationManager manager = getSystemService(android.app.NotificationManager.class);
			android.app.NotificationChannel channel = manager.getNotificationChannel(SendService.CHANNEL);
			boolean enabled = manager.areNotificationsEnabled();
			boolean blocked = enabled
					&& channel != null && channel.getImportance() == android.app.NotificationManager.IMPORTANCE_NONE;
			notificationHint.setVisibility(blocked || !enabled ? View.VISIBLE : View.GONE);
			notificationHint.setOnClickListener(v -> {
				Intent intent = new Intent(blocked ? Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS
						: Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, getPackageName());
				if (blocked) intent.putExtra(Settings.EXTRA_CHANNEL_ID, SendService.CHANNEL);
				try { startActivity(intent); } catch (RuntimeException unavailable) { openAppSettings(); }
			});
		}

		private void build() {

			int card = daemonUp(status) ? (signedIn(status) ? 0 : R.string.not_signed_in)
					: (daemonStarting(status) ? 0 : R.string.daemon_stopped_card);
			if (headerCard != card || empty != peerList.isEmpty()) {
				headerCard = card;
				empty = peerList.isEmpty();
				pSend.removeAllViews();
				if (card == R.string.daemon_stopped_card) stoppedCard();
				else if (card == R.string.not_signed_in) signInCard();
				if (empty) emptyPeers(group(pSend, getString(R.string.choose_devices)));
				else pSend.addView(Ui.section(MainActivity.this, getString(R.string.choose_devices), card == 0));
			}
			peerAdapter.submit(peerList);
			if (sendBtn == null || footerSignedIn != signedIn(status)) buildFooter();
			updateFiles();
		}

		private void buildFooter() {
			footerSignedIn = signedIn(status);
			sendFooter.removeAllViews();
			pending = null;
			pendingCount = null;
			buttonIcon = 0;
			content = group(sendFooter, getString(R.string.send_content));
			content.setBackground(null);
			content.setClipToOutline(false);

			// File selection and text transfer share the selected recipients above.
			sendBtn = Ui.tonal(MainActivity.this, getString(R.string.send_files));
			sendBtn.setCompoundDrawablePadding(dp(10));
			sendBtn.setOnClickListener(v -> onSendPressed());
			Ui.pressable(sendBtn);
			LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
					ViewGroup.LayoutParams.MATCH_PARENT, dp(52));
			content.addView(sendBtn, slp);
			notificationHint = Ui.tonal(MainActivity.this, getString(R.string.send_enable_notifications));
			content.addView(notificationHint, new LinearLayout.LayoutParams(-1, dp(48)));
			refreshNotificationHint();
			missingBtn = Ui.tonal(MainActivity.this, "");
			missingBtn.setOnClickListener(v -> {
				String expected = account();
				Set<String> absent = new LinkedHashSet<>(chosen);
				absent.removeIf(peers::containsKey);
				Sheet.confirm(MainActivity.this, getString(R.string.peer_remove_missing),
						getString(R.string.peer_remove_missing_body), getString(R.string.peer_remove_missing), () -> {
							if (expected.isEmpty() || !expected.equals(account())) {
								toast(getString(R.string.send_account_changed)); return;
							}
							chosen.removeIf(key -> absent.contains(key) && !peers.containsKey(key));
							saveTargets(); updateButton();
						});
			});
			content.addView(missingBtn, new LinearLayout.LayoutParams(-1, dp(48)));
			if (footerSignedIn) clipboard.attach(content);
		}

		private void updateFiles() {
			if (sendBtn == null) return;
			if (!pendingUris.isEmpty()) {
				if (pending == null) pendingCard();
				setText(pendingCount, getString(R.string.pending_ready, pendingUris.size()));
			}
			if (pending != null) pending.setVisibility(pendingUris.isEmpty() ? View.GONE : View.VISIBLE);
			updateButton();
		}

		/** The device list with nothing in it still has to explain itself. */
		private void emptyPeers(LinearLayout g) {
			LinearLayout box = new LinearLayout(MainActivity.this);
			box.setOrientation(LinearLayout.VERTICAL);
			box.setGravity(Gravity.CENTER_HORIZONTAL);
			box.setPadding(dp(28), dp(36), dp(28), dp(36));

			box.addView(Ui.icon(MainActivity.this, R.drawable.ic_device, Theme.hint),
					new LinearLayout.LayoutParams(dp(56), dp(56)));

			TextView title = Ui.label(MainActivity.this, getString(R.string.no_peers_short), 18f, Theme.text);
			title.setTypeface(null, android.graphics.Typeface.BOLD);
			title.setGravity(Gravity.CENTER);
			title.setPadding(0, dp(16), 0, 0);
			box.addView(title);

			TextView sub = Ui.label(MainActivity.this, getString(R.string.no_peers_body), 13.5f, Theme.text2);
			sub.setGravity(Gravity.CENTER);
			sub.setLineSpacing(dp(4), 1f);
			sub.setPadding(dp(8), dp(7), dp(8), 0);
			box.addView(sub);

			g.addView(box);
		}

		/** What is waiting to go: the files that arrived through the share sheet. */
		private void pendingCard() {
			LinearLayout card = pending = new LinearLayout(MainActivity.this);
			card.setOrientation(LinearLayout.HORIZONTAL);
			card.setGravity(Gravity.CENTER_VERTICAL);
			card.setPadding(dp(4), dp(8), dp(4), dp(8));
			LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
					ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
			lp.bottomMargin = dp(8);
			content.addView(card, 0, lp);

			card.addView(Ui.icon(MainActivity.this, R.drawable.ic_send, Theme.accent), settingsIconParams());

			LinearLayout col = col();
			TextView t = pendingCount = Ui.label(MainActivity.this, "",
					15f, Theme.text);
			t.setTypeface(null, android.graphics.Typeface.BOLD);
			col.addView(t);
			TextView s = Ui.label(MainActivity.this, getString(R.string.pending_hint), 12.5f, Theme.text2);
			s.setPadding(0, dp(3), 0, 0);
			col.addView(s);
			card.addView(col, new LinearLayout.LayoutParams(0,
					ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

			TextView clear = chip(getString(R.string.clear));
			clear.setOnClickListener(v -> {
				releasePending();
				updateFiles();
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

			TextView go = Ui.button(MainActivity.this, getString(R.string.start_daemon), true);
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

			TextView go = Ui.button(MainActivity.this, getString(R.string.sign_in), true);
			go.setOnClickListener(v -> doLogin());
			Ui.pressable(go);
			LinearLayout.LayoutParams glp = new LinearLayout.LayoutParams(
					ViewGroup.LayoutParams.MATCH_PARENT, dp(52));
			glp.topMargin = dp(18);
			card.addView(go, glp);

			if (!up) {
				TextView hint = Ui.label(MainActivity.this, getString(R.string.sign_in_needs_daemon), 12.5f,
						Theme.hint);
				hint.setPadding(0, dp(12), 0, 0);
				card.addView(hint);
			}
		}

		/** A card that states one problem, then offers the one thing that fixes it. */
		private LinearLayout stateCard(int icon, String title, String body, int tone, int container) {
			LinearLayout card = new LinearLayout(MainActivity.this);
			card.setOrientation(LinearLayout.VERTICAL);
			card.setPadding(dp(20), dp(20), dp(20), dp(20));
			card.setBackground(Ui.outlined(MainActivity.this,
					Theme.mix(Theme.surfaceContainerHigh, container,
							Theme.isDark ? 0.26f : 0.34f),
					Theme.withAlpha(tone, 0x3D), 24f, 1f));
			card.setClipToOutline(true);

			LinearLayout head = new LinearLayout(MainActivity.this);
			head.setOrientation(LinearLayout.HORIZONTAL);
			head.setGravity(Gravity.CENTER_VERTICAL);
			head.addView(Ui.icon(MainActivity.this, icon, tone),
					settingsIconParams());

			LinearLayout col = col();
			TextView t = Ui.label(MainActivity.this, title, 17f, Theme.text);
			t.setTypeface(null, android.graphics.Typeface.BOLD);
			t.setLetterSpacing(-0.02f);
			col.addView(t);
			TextView d = Ui.label(MainActivity.this, body, 13.5f, Theme.text2);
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
				if (items == peers) return;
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
						v -> launchPicker(java.util.Collections.singletonList(item.key)));
				row.addView(send, new LinearLayout.LayoutParams(dp(44), dp(44)));
				row.setOnClickListener(v -> select());
				toggle.setOnCheckedChangeListener(on -> select());
			}

			void select() {
				if (!enabled || item.key.isEmpty()) return;
				if (!chosen.contains(item.key) && chosen.size() >= SendQueue.MAX_RECIPIENTS) {
					toast(getString(R.string.peer_selection_limit)); toggle.bindChecked(false); return;
				}
				boolean now = chosen.add(item.key);
				if (!now) chosen.remove(item.key);
				toggle.setChecked(now);
				saveTargets();
				updateButton();
			}

			void bind(Api.Peer p, boolean first, boolean last) {
				if (item == null || first != top || last != bottom) {
					top = first;
					bottom = last;
					row.setBackground(Ui.groupedRow(MainActivity.this, top, bottom));
				}
				boolean up = p.online;
				boolean selectable = peers.get(p.key) == p && ClipRequest.validKey(account());
				toggle.bindChecked(chosen.contains(p.key) && selectable);
				if (item == p && enabled == selectable) return;
				enabled = selectable;
				item = p;
				device.setImageResource(Ui.deviceIcon(p.os, p.name));
				device.setColorFilter(up ? Theme.text : Theme.hint);
				name.setText(p.name);
				name.setTextColor(up ? Theme.text : Theme.text2);
				toggle.setEnabled(selectable);
				toggle.setAlpha(selectable ? 1f : 0.4f);
				send.setEnabled(p.file && selectable);
				send.setAlpha(send.isEnabled() ? 1f : 0.35f);
				send.setColorFilter(send.isEnabled() ? Theme.accent : Theme.hint);
				String when = up ? "" : lastSeenLabel(p.lastSeen);
				address.setText(p.ip + (p.os.isEmpty() ? "" : "  ·  " + p.os));
				state.setTextColor(up ? Theme.success : Theme.text2);
				state.setText(up ? getString(R.string.peer_online)
						: getString(R.string.peer_offline_label) + (when.isEmpty() ? "" : "  ·  " + when));
			}
		}

		private View iconButton(int drawable, int color, int label, View.OnClickListener l) {
			ImageView v = new ImageView(MainActivity.this);
			v.setImageResource(drawable);
			v.setColorFilter(color);
			v.setContentDescription(getString(label));
			v.setPadding(dp(12), dp(12), dp(12), dp(12));
			v.setClickable(true);
			v.setFocusable(true);
			v.setBackground(Ui.press(MainActivity.this, 999f));
			v.setOnClickListener(l);
			return v;
		}


		private void updateButton() {
			if (sendBtn == null) return;
			int n = 0, missing = 0;
			Api.Peer only = null;
			for (String key : chosen) {
				Api.Peer p = peers.get(key);
				if (p == null) missing++;
				else if (p.file) { n++; only = p; }
			}
			boolean on = signedIn(status) && ClipRequest.validKey(account()) && !session().isEmpty() && n > 0;
			boolean hasFiles = !pendingUris.isEmpty();
			int icon = hasFiles ? R.drawable.ic_send : R.drawable.ic_folder;
			if (buttonIcon != icon || sendBtn.isEnabled() != on) {
				sendBtn.setEnabled(on);
				int foreground = on ? Theme.primary : Theme.onSurfaceVariant;
				sendBtn.setTextColor(foreground);
				sendBtn.setBackground(hasFiles ? Ui.primaryButton(MainActivity.this, on)
						: Ui.groupedRow(MainActivity.this, true, true));
				android.graphics.drawable.Drawable action = getDrawable(icon).mutate();
				action.setBounds(0, 0, dp(19), dp(19));
				action.setTint(foreground);
				sendBtn.setCompoundDrawables(action, null, null, null);
				buttonIcon = icon;
			}
			if (hasFiles && n == 1) setText(sendBtn, getString(R.string.send_to, only.name));
			else if (hasFiles && n > 1) setText(sendBtn, getString(R.string.send_to_n, n));
			else if (!signedIn(status)) setText(sendBtn, getString(R.string.send_need_signin));
			else if (chosen.isEmpty()) setText(sendBtn, getString(R.string.pick_a_device));
			else setText(sendBtn, getString(R.string.send_files));
			if (missingBtn != null) {
				missingBtn.setVisibility(missing > 0 && selectionAccount.equals(account()) && !account().isEmpty() ? View.VISIBLE : View.GONE);
				setText(missingBtn, getString(R.string.peer_missing_count, missing));
			}
		}

		private TextView chip(CharSequence label) {
			TextView b = Ui.label(MainActivity.this, label, 13f, Theme.onSecondaryContainer);
			b.setTypeface(null, android.graphics.Typeface.BOLD);
			b.setGravity(Gravity.CENTER);
			b.setMinHeight(dp(38));
			b.setPadding(dp(16), dp(9), dp(16), dp(9));
			b.setBackground(Ui.textButton(MainActivity.this));
			b.setClickable(true);
			b.setFocusable(true);
			Ui.pressable(b);
			return b;
		}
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

	private final ClipboardPanel clipboard = new ClipboardPanel(this, this::account, this::session,
			this::currentTextTargets, () -> chosen.size(), this::addClipboardFiles, this::sendStarted);

	String account() {
		String key = status == null ? "" : status.optString("account");
		return signedIn(status) && ClipRequest.validKey(key) ? key : "";
	}
	String session() {
		String value = status == null ? "" : status.optString("session");
		return ClipRequest.validSession(value) ? value : "";
	}

	private List<Api.Peer> currentTextTargets() {
		List<Api.Peer> selected = new ArrayList<>();
		for (String key : chosen) {
			Api.Peer peer = peers.get(key);
			if (peer != null && peer.text) selected.add(peer);
		}
		return selected;
	}

	private final Runnable clipboardObserver = clipboard::reconcile;

	private void sendStarted() {
		toast(getString(R.string.send_queued));
	}

	private void onSendPressed() {
		List<String> to = currentTargets();
		if (to.isEmpty()) {
			toast(getString(R.string.send_no_eligible_file));
			return;
		}
		if (!pendingUris.isEmpty()) {
			if (dispatch(new ArrayList<>(pendingUris), to, account(), session())) {
				pendingUris.clear();
				sendPage.updateFiles();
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

	private void saveTargets() {
		if (!selectionAccount.isEmpty() && selectionAccount.equals(account()))
			getPreferences(0).edit().putString("targetPeerKeys." + selectionAccount, String.join(",", chosen)).apply();
	}

	private List<String> currentTargets() {
		List<String> result = new ArrayList<>(chosen);
		result.removeIf(key -> !peers.containsKey(key) || !peers.get(key).file);
		if (!result.isEmpty() && result.size() < chosen.size())
			toast(getString(R.string.send_skipped_targets, chosen.size() - result.size()));
		return result;
	}

	private void launchPicker(List<String> ids) {
		if (ids.isEmpty()) {
			toast(getString(R.string.pick_a_device));
			return;
		}
		String expectedAccount = account(), expectedSession = session();
		if (expectedAccount.isEmpty() || expectedSession.isEmpty()) return;
		lastPickAccount = expectedAccount;
		lastPickSession = expectedSession;
		lastPick.clear();
		lastPick.addAll(ids);
		Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT)
				.addCategory(Intent.CATEGORY_OPENABLE)
				.setType("*/*")
				.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
		try {
			startActivityForResult(i, REQ_PICK);
		} catch (Exception e) {
			clearPick();
			toast(getString(R.string.no_picker));
		}
	}

	private void clearPick() {
		lastPick.clear();
		lastPickAccount = lastPickSession = "";
	}

	@Override
	protected void onActivityResult(int req, int result, Intent data) {
		super.onActivityResult(req, result, data);
		if (req == REQ_TREE) {
			if (result == RESULT_OK && data != null) adoptReceiveResult(data);
			return;
		}
		if (req != REQ_PICK) return;
		if (result != RESULT_OK || data == null) {
			clearPick(); return;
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
			clearPick();
			if (uris.isEmpty()) {
				toast(getString(R.string.nothing_picked));
			}
			return;
		}
		if (uris.stream().anyMatch(u -> u == null || !"content".equals(u.getScheme())) || !SendService.validFileInputs(uris)) {
			toast(getString(R.string.send_file_limit));
		} else if (!dispatch(uris, new ArrayList<>(lastPick), lastPickAccount, lastPickSession)) {
			appendPending(uris);
			sendPage.updateFiles();
		}
		clearPick();
	}

	private boolean dispatch(List<Uri> uris, List<String> to, String expectedAccount, String expectedSession) {
		if (!SendService.validFileInputs(uris)) { toast(getString(R.string.send_file_limit)); return false; }
		if (expectedAccount.isEmpty() || expectedSession.isEmpty() || !expectedAccount.equals(account()) || !expectedSession.equals(session())) {
			toast(getString(R.string.send_account_changed)); return false;
		}
		List<Api.Peer> selected = new ArrayList<>();
		Set<String> unique = new LinkedHashSet<>(to);
		for (String key : unique) {
			Api.Peer peer = peers.get(key);
			if (peer != null && peer.file) selected.add(peer);
		}
		if (selected.isEmpty() || uris.isEmpty()) {
			toast(getString(R.string.send_no_eligible_file));
			return false;
		}
		if (selected.size() < unique.size()) toast(getString(R.string.send_skipped_targets, unique.size() - selected.size()));
		SendService.Job job = SendService.files(this, expectedAccount, expectedSession, uris, selected);
		if (job == null) {
			toast(getString(R.string.send_queue_full));
			return false;
		}
		sendStarted();
		return true;
	}

	void rebuildSettings() {
		dirty[TAB_SETTINGS] = true;
		buildTab(TAB_SETTINGS);
	}

	void addToggle(int tab, LinearLayout g, int icon, String key, String label,
			String desc, JSONObject initial) {
		addToggle(tab, g, icon, key, label, desc, initial, null);
	}

	void addToggle(int tab, LinearLayout g, int icon, String key, String label,
			String desc, JSONObject initial, String capability) {
		JSONObject flags = initial.optJSONObject("prefs");
		Ui.Toggle sw = addSwitch(g, icon, label, desc, flags != null && flags.optBoolean(key),
				checked -> {
					if (Api.supportsNetworkCapability(status, capability)) {
						applyPref(key, String.valueOf(checked), label);
					} else syncControls();
				});
		bind(tab, initial, snapshot -> {
			JSONObject prefs = snapshot.optJSONObject("prefs");
			int reason = unavailableReason(snapshot, tab, capability);
			View row = (View) sw.getParent();
			sw.setChecked(controlMutation.shown(key, prefs != null && prefs.optBoolean(key)));
			setSubtitle(row, reason == 0 ? desc : getString(reason));
			setRowEnabled(sw, reason == 0 && !controlMutation.active(), reason == 0);
		});
	}

	static int unavailableReason(JSONObject st, int tab, String capability) {
		if (daemonStarting(st)) return R.string.loading;
		if (!daemonUp(st)) return R.string.needs_daemon;
		if (!ClipRequest.validKey(st.optString("account"))) return R.string.not_signed_in;
		if (!ClipRequest.validSession(st.optString("session"))
				|| (tab == TAB_NETWORK && st.optJSONObject("network") == null)
				|| (capability != null && st.optJSONObject("networkCapabilities") == null))
			return R.string.network_unavailable;
		return Api.supportsNetworkCapability(st, capability) ? 0 : R.string.unsupported_core;
	}

	/** Pending writes lock inputs without fading every control on the page. */
	void setRowEnabled(Ui.Toggle sw, boolean enabled, boolean available) {
		sw.setEnabled(enabled);
		View row = sw.getParent() instanceof View ? (View) sw.getParent() : null;
		if (row != null) {
			row.setEnabled(enabled);
			row.setAlpha(available ? 1f : 0.52f);
		}
	}

	void setActionAvailable(View row, boolean available) {
		row.setEnabled(available && !controlMutation.active());
		row.setAlpha(available ? 1f : 0.52f);
	}

	static void setText(TextView view, String text) {
		if (view != null && !android.text.TextUtils.equals(view.getText(), text)) view.setText(text);
	}

	static void setSubtitle(View row, String text) {
		TextView sub = row.findViewById(R.id.rowSub);
		if (sub == null) return;
		setText(sub, text);
		sub.setVisibility(text == null || text.isEmpty() ? View.GONE : View.VISIBLE);
	}

	private void acceptControlStatus(JSONObject st) {
		controlMutation.clear();
		// Rebind controls once, including those with unchanged confirmed values.
		for (int tab = TAB_NETWORK; tab < TAB_COUNT; tab++) dirty[tab] = true;
		if (resumed) monitor.commandChanged(st);
		else render(st);
	}

	private void rejectControl(Exception error) {
		controlMutation.clear();
		syncControls();
		toast(error instanceof Root.Denied ? getString(R.string.need_root_short)
				: getString(R.string.failed, errorText(error)));
		refresh();
	}

	void applyPref(String key, String value, String label) {
		applyPref(key, value, label, account(), session());
	}

	@FunctionalInterface
	private interface ControlCommand { JSONObject run() throws Exception; }

	private void runControl(String key, Boolean requested, ControlCommand command,
			java.util.function.Consumer<JSONObject> success) {
		if (status == null || !controlMutation.begin(key, requested)) { syncControls(); return; }
		syncControls();
		new Thread(() -> {
			try {
				JSONObject st = command.run();
				ui.post(() -> {
					if (isDestroyed() || isFinishing()) return;
					acceptControlStatus(st);
					success.accept(st);
				});
			} catch (Exception e) {
				ui.post(() -> { if (!isDestroyed() && !isFinishing()) rejectControl(e); });
			}
		}, "tailnova-control").start();
	}

	void applyPref(String key, String value, String label, String expectedAccount, String expectedSession) {
		if (expectedAccount.isEmpty() || expectedSession.isEmpty() || !expectedAccount.equals(account()) || !expectedSession.equals(session())) {
			toast(getString(R.string.send_account_changed)); syncControls(); return;
		}
		if (!daemonUp(status)) { syncControls(); return; }
		Boolean requested = "true".equals(value) ? Boolean.TRUE : "false".equals(value) ? Boolean.FALSE : null;
		runControl(key, requested, () -> Api.set(key, value, expectedAccount, expectedSession), st -> {
			int message = "exit-node".equals(key) || "advertise-routes".equals(key)
					? R.string.network_pref_saved : Boolean.parseBoolean(value) ? R.string.turned_on : R.string.turned_off;
			toast(getString(message, label));
		});
	}

	// Keep raw daemon and server diagnostics in the underlying exceptions, outside the translated UI.
	String errorText(Throwable e) {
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

	void service(String action) {
		Boolean requested = "start".equals(action) ? Boolean.TRUE : "stop".equals(action) ? Boolean.FALSE : null;
		runControl("service", requested, () -> Api.service(action), st -> toast(getString(R.string.done)));
	}

	void doLogin() {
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

	void setWirelessAdb(boolean on) {
		runControl("adb", on, () -> {
			Api.adbWireless(on);
			return Api.status();
		}, st -> {
			boolean enabled = Api.adbWirelessOn(st);
			String ip = tsAddress(st, false);
			if (enabled && !ip.isEmpty()) {
				String command = "adb connect " + ip + ":" + st.optString("adbPort").trim();
				if (setClipboard(command)) { toast(getString(R.string.copied, command)); return; }
			}
			toast(getString(enabled ? R.string.wireless_adb_on_toast : R.string.wireless_adb_off_toast));
		});
	}

	String tsAddress(JSONObject st, boolean ipv6) {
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

	void open(String url) {
		try {
			startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
		} catch (Exception e) {
			toast(getString(R.string.no_browser));
		}
	}

	LinearLayout group(LinearLayout parent, String heading) {
		boolean first = parent.getChildCount() == 0 && parent != sendFooter;
		parent.addView(Ui.section(this, heading, first));
		LinearLayout card = Ui.card(this);
		parent.addView(card, new LinearLayout.LayoutParams(-1, -2));
		return card;
	}

	TextView value(LinearLayout g, String label, String v) {
		return value(g, 0, label, v);
	}

	TextView value(LinearLayout g, int icon, String label, String v) {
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

	LinearLayout copyRow(LinearLayout group, int icon, int label) {
		LinearLayout row = action(group, icon, getString(label), "—", null);
		TextView value = row.findViewById(R.id.rowSub);
		value.setTextDirection(View.TEXT_DIRECTION_LTR);
		value.setMaxLines(Integer.MAX_VALUE);
		row.setBackground(Ui.press(this, 0f));
		row.setOnClickListener(v -> {
			if (v.isEnabled()) copy(value.getText().toString());
		});
		Ui.pressable(row);

		ImageView copyIcon = Ui.icon(this, R.drawable.ic_copy, Theme.hint);
		copyIcon.setId(android.R.id.icon);
		LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(16), dp(16));
		lp.setMarginStart(dp(12));
		row.addView(copyIcon, lp);
		return row;
	}

	static void setCopyValue(LinearLayout row, String value) {
		boolean available = !android.text.TextUtils.isEmpty(value);
		setText(row.findViewById(R.id.rowSub), available ? value : "—");
		row.setClickable(available);
		row.setEnabled(available);
		row.findViewById(android.R.id.icon).setVisibility(available ? View.VISIBLE : View.GONE);
	}

	View action(LinearLayout g, String title, String sub, View.OnClickListener l) {
		return action(g, 0, title, sub, l);
	}

	LinearLayout action(LinearLayout g, int icon, String title, String sub,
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

	Ui.Toggle addSwitch(LinearLayout g, String title, String sub, boolean on,
			OnChecked l) {
		return addSwitch(g, 0, title, sub, on, l);
	}

	Ui.Toggle addSwitch(LinearLayout g, int icon, String title, String sub, boolean on,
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

	interface OnChecked {
		void on(boolean checked);
	}

	TextView note(LinearLayout parent, String text) {
		TextView t = Ui.label(this, text, 13f, Theme.hint);
		t.setLineSpacing(dp(4), 1f);
		t.setPadding(dp(6), dp(16), dp(6), 0);
		parent.addView(t);
		return t;
	}

	void toast(String msg) {
		Snack.show(this, msg);
	}

	int dp(int v) {
		return (int) (v * getResources().getDisplayMetrics().density);
	}
}
