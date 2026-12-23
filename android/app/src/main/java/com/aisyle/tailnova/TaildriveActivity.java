// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.widget.*;
import org.json.*;
import java.util.*;
import java.util.concurrent.*;

public final class TaildriveActivity extends Activity {
    private int paper, ink, muted, line;
    private boolean dark;
    private android.graphics.drawable.GradientDrawable shape(int radius) {
        android.graphics.drawable.GradientDrawable shape = new android.graphics.drawable.GradientDrawable();
        shape.setColor(paper);
        shape.setCornerRadius(dp(radius));
        shape.setStroke(dp(1), line);
        return shape;
    }
    private TextView actionLabel(String label) {
        TextView b = Ui.label(this, label, 14, ink);
        b.setGravity(android.view.Gravity.CENTER);
        b.setMinHeight(dp(48));
        b.setPadding(dp(14), dp(10), dp(14), dp(10));
        b.setFocusable(true);
        b.setClickable(true);
        b.setBackground(new android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(dark ? 0x44ffffff : 0x24555555), shape(12), null));
        return b;
    }
    private void applySystemColors() {
        dark = Theme.systemIsDark(this);
        paper = dark ? 0xff000000 : 0xffffffff;
        ink = dark ? 0xffffffff : 0xff161616;
        muted = dark ? 0xffc7c7c7 : 0xff555555;
        line = dark ? 0xff666666 : 0xffcccccc;
        setTheme(dark ? R.style.Theme_Share_Dark : R.style.Theme_Share_Light);
        android.view.Window window = getWindow();
        window.setBackgroundDrawable(new android.graphics.drawable.ColorDrawable(paper));
        window.setStatusBarColor(paper);
        window.setNavigationBarColor(paper);
        View decor = window.getDecorView();
        if (android.os.Build.VERSION.SDK_INT >= 29) decor.setForceDarkAllowed(false);
        int lightBars = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
        if (android.os.Build.VERSION.SDK_INT >= 26) lightBars |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        int flags = dark ? decor.getSystemUiVisibility() & ~lightBars : decor.getSystemUiVisibility() | lightBars;
        decor.setSystemUiVisibility(flags);
    }
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final ExecutorService work = Executors.newSingleThreadExecutor();
    private final ArrayDeque<Integer> pages = new ArrayDeque<>();
    private LinearLayout root, rows, introCard;
    private TextView heading, status, jobLabel, cancel;
    private ScrollView pageScroll;
    private String displayedPath;
    private String path = "/", scope = "-", job = "", filename = "";
    private int offset, seq;
    private boolean active;
    private final Runnable poll = this::poll;
    private int dp(int n) {
        return Ui.dp(this, n);
    }
    private TextView act(LinearLayout parent, int res, Runnable fn) {
        TextView b = actionLabel(getString(res));
        boolean row = parent.getOrientation() == LinearLayout.HORIZONTAL;
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(row ? -2 : -1, -2);
        if (row) lp.setMarginEnd(dp(8)); else lp.topMargin = dp(6);
        parent.addView(b, lp);
        b.setOnClickListener(v -> fn.run());
        return b;
    }
    private void addTutorial(LinearLayout parent) {
        final String doc;
        try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.InputStreamReader(
                getResources().openRawResource(R.raw.taildrive_setup), java.nio.charset.StandardCharsets.UTF_8))) {
            StringBuilder b = new StringBuilder();
            for (String s; (s = r.readLine()) != null;) b.append(s).append('\n');
            doc = b.toString();
        } catch (java.io.IOException e) { return; }
        LinearLayout pane = new LinearLayout(this);
        pane.setOrientation(LinearLayout.VERTICAL);
        act(parent, R.string.drive_tutorial, () -> pane.setVisibility(
                pane.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE));
        parent.addView(pane);
        pane.setVisibility(View.GONE);
        java.util.regex.Matcher blocks = java.util.regex.Pattern.compile("```jsonc\\n(.*?)\\n```",
                java.util.regex.Pattern.DOTALL).matcher(doc);
        for (int i=0; i<2 && blocks.find(); i++) {
            final String value = blocks.group(1);
            act(pane, i==0 ? R.string.drive_copy_attrs : R.string.drive_copy_grant, () -> {
                android.content.ClipboardManager cb = getSystemService(android.content.ClipboardManager.class);
                if (cb != null) {
                    cb.setPrimaryClip(android.content.ClipData.newPlainText("Taildrive JSON", value));
                    if(android.os.Build.VERSION.SDK_INT<33)Toast.makeText(this, R.string.drive_guide_copied, Toast.LENGTH_SHORT).show();
                }
            });
        }
        TextView guide=Ui.label(this,doc.replaceFirst("^# ", "").replace("```jsonc\n","").replace("```\n",""),14,ink);
        guide.setTextIsSelectable(true);
        pane.addView(guide);
    }
    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        applySystemColors();
        if (b != null) {
            path = b.getString("path", "/");
            scope = b.getString("scope", "-");
        }
        job = getPreferences(0).getString("download", "");
        filename = getPreferences(0).getString("file", "");
        pageScroll = new ScrollView(this);
        pageScroll.setFillViewport(true);
        pageScroll.setBackgroundColor(paper);
        setContentView(pageScroll);
        FrameLayout center = new FrameLayout(this);
        pageScroll.addView(center);
        root = new LinearLayout(this) {
            @Override protected void onMeasure(int width, int height) {
                int capped = Math.min(View.MeasureSpec.getSize(width), dp(620));
                super.onMeasure(View.MeasureSpec.makeMeasureSpec(capped, View.MeasureSpec.EXACTLY), height);
            }
        };
        center.addView(root, new FrameLayout.LayoutParams(-1, -2, android.view.Gravity.TOP | android.view.Gravity.CENTER_HORIZONTAL));
        root.setOrientation(1);
        root.setPadding(dp(20), dp(20), dp(20), dp(24));
        root.setBackgroundColor(paper);
        TextView brand = Ui.label(this,"TAILDRIVE",12,muted);
        brand.setLetterSpacing(.12f);
        root.addView(brand);
        TextView title = Ui.pageTitle(this, R.string.drive_title);
        title.setTextColor(ink);
        root.addView(title);
        TextView caption = Ui.label(this, getString(R.string.drive_intro), 14, muted);
        caption.setPadding(0,dp(4),0,dp(14));
        root.addView(caption);
        LinearLayout bar = new LinearLayout(this);
        root.addView(bar);
        act(bar, R.string.drive_back, this::up);
        act(bar, R.string.drive_retry, this::load);
        heading = Ui.label(this, "", 18, ink);
        heading.setTypeface(null, android.graphics.Typeface.BOLD);
        heading.setPadding(0,dp(18),0,dp(6));
        if (android.os.Build.VERSION.SDK_INT >= 28) heading.setAccessibilityHeading(true);
        heading.setTextIsSelectable(true);
        root.addView(heading);
        status = Ui.label(this, "", 14, muted);
        root.addView(status);
        jobLabel = Ui.label(this, "", 14, ink);
        root.addView(jobLabel);
        cancel = act(root, R.string.drive_cancel, () -> {
            String id = job;
            if (!id.isEmpty())
                work.execute(() -> {
                    try {
                        Api.drive("cancel", id);
                    } catch (Exception ignored) {
                    }
                });
        });
        cancel.setVisibility(View.GONE);
        rows = new LinearLayout(this);
        rows.setOrientation(LinearLayout.VERTICAL);
        root.addView(rows);
        introCard = new LinearLayout(this);
        introCard.setOrientation(LinearLayout.VERTICAL);
        introCard.setBackground(shape(16));
        introCard.setPadding(dp(16), dp(12), dp(16), dp(12));
        introCard.addView(Ui.label(this, getString(R.string.drive_setup_title), 16, ink));
        TextView details = Ui.label(this, getString(R.string.drive_setup_intro), 14, muted);
        details.setPadding(0, dp(6), 0, dp(8));
        introCard.addView(details);
        addTutorial(introCard);
        act(introCard, R.string.drive_console, this::openConsole);
        LinearLayout.LayoutParams cardParams = new LinearLayout.LayoutParams(-1,-2);
        cardParams.topMargin = dp(20);
        root.addView(introCard,cardParams);
        load();
    }
    @Override
    protected void onSaveInstanceState(Bundle b) {
        super.onSaveInstanceState(b);
        b.putString("path", path);
        b.putString("scope", scope);
    }
    @Override
    protected void onResume() {
        super.onResume();
        if(reloadAfterConsole){reloadAfterConsole=false;load();}
        active = true;
        if (!job.isEmpty()) {
            jobLabel.setText(getString(R.string.drive_download, filename));
            cancel.setVisibility(View.VISIBLE);
            ui.post(poll);
        }
    }
    @Override
    protected void onPause() {
        active = false;
        ui.removeCallbacks(poll);
        super.onPause();
    }
    @Override
    protected void onDestroy() {
        super.onDestroy();
        ui.removeCallbacksAndMessages(null);
        work.shutdownNow();
    }
    private static final String CONSOLE_URL = "https://login.tailscale.com/admin/acls";
    private boolean reloadAfterConsole;
    private void openConsole() {
        try {
            startActivity(new android.content.Intent(android.content.Intent.ACTION_VIEW, android.net.Uri.parse(CONSOLE_URL)));
            reloadAfterConsole = true;
        } catch (android.content.ActivityNotFoundException | SecurityException e) {
            status.setText(R.string.drive_admin_unavailable);
        }
    }
    private boolean alive() {
        return !isDestroyed() && !isFinishing();
    }
    @Override
    public void onBackPressed() {
        up();
    }
    private void up() {
        if (path.equals("/")) {
            finish();
            return;
        }
        int i = path.lastIndexOf('/');
        path = i <= 0 ? "/" : path.substring(0, i);
        pages.clear();
        offset = 0;
        load();
    }
    private String why(Exception e) {
        String m = String.valueOf(e.getMessage());
        int res;
        switch (m) {
            case "drive-offline":
                res = R.string.drive_offline;
                break;
            case "drive-state-unknown":
                res = R.string.drive_unknown;
                break;
            case "drive-setup-needed":
                res = R.string.drive_setup_needed;
                break;
            case "drive-denied":
                res = R.string.drive_denied;
                break;
            case "drive-account":
                res = R.string.drive_account;
                break;
            case "drive-not-found":
                res = R.string.drive_missing;
                break;
            case "drive-busy":
                res = R.string.drive_busy;
                break;
            case "drive-save":
                res = R.string.drive_savefail;
                break;
            case "drive-list-limit":
                res = R.string.drive_large;
                break;
            case "invalid command":
            case "unknown command":
                res = R.string.drive_update;
                break;
            case "drive-canceled":
            case "drive-job-gone":
                res = R.string.drive_canceled;
                break;
            default:
                return getString(R.string.drive_failed, m);
        }
        return getString(res);
    }
    private void load() {
        int token = ++seq;
        String dir = path;
        int at = offset;
        String expected = (dir.equals("/") && at == 0) ? "-" : scope;
        introCard.setVisibility(dir.equals("/") ? View.VISIBLE : View.GONE);
        heading.setText(dir.equals("/") ? getString(R.string.drive_browse_heading) : dir);
        if (!dir.equals(displayedPath)) pageScroll.scrollTo(0,0);
        displayedPath=dir;
        rows.removeAllViews();
        status.setText(R.string.drive_loading);
        work.execute(() -> {
            try {
                JSONObject reply = Api.drive("list", dir, String.valueOf(at), expected);
                JSONArray arr = reply.getJSONArray("items");
                ui.post(() -> {
                    if (!alive() || token != seq)
                        return;
                    scope = reply.optString("scope", "-");
                    rows.removeAllViews();
                    status.setText(arr.length() == 0 ? getString(dir.equals("/") ? R.string.drive_root_empty : R.string.drive_empty) : "");
                    if (!pages.isEmpty())
                        act(rows, R.string.drive_prev, () -> {
                            offset = pages.pop();
                            load();
                        });
                    for (int i = 0; i < arr.length(); i++) {
                        JSONObject item = arr.optJSONObject(i);
                        if (item == null)
                            continue;
                        String name = item.optString("name");
                        boolean folder = item.optBoolean("folder");
                        TextView b = actionLabel(name);
                        android.graphics.drawable.Drawable icon = getDrawable(folder ? R.drawable.ic_folder : R.drawable.ic_download).mutate();
                        icon.setTint(muted); icon.setBounds(0,0,dp(20),dp(20));
                        android.graphics.drawable.Drawable arrow = null;
                        if (folder) {
                            arrow=getDrawable(R.drawable.ic_chevron).mutate();
                            arrow.setTint(muted); arrow.setBounds(0,0,dp(16),dp(16));
                        }
                        b.setCompoundDrawablesRelative(icon,null,arrow,null);
                        b.setCompoundDrawablePadding(dp(12));
                        b.setMinHeight(dp(52));
                        b.setPadding(dp(4),dp(12),dp(4),dp(12));
                        b.setBackground(new android.graphics.drawable.RippleDrawable(
                            android.content.res.ColorStateList.valueOf(dark ? 0x44ffffff : 0x24555555),
                            new android.graphics.drawable.ColorDrawable(paper),null));
                        b.setContentDescription(getString(folder ? R.string.drive_folder_row : R.string.drive_file_row,name));
                        b.setGravity(android.view.Gravity.START | android.view.Gravity.CENTER_VERTICAL);
                        b.setSingleLine(false);
                        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
                        rows.addView(b, lp);
                        View rule=new View(this); rule.setBackgroundColor(line);
                        rows.addView(rule,new LinearLayout.LayoutParams(-1,1));
                        String child = (dir.equals("/") ? "" : dir) + "/" + name;
                        b.setOnClickListener(v -> {
                            if (folder) {
                                path = child;
                                offset = 0;
                                pages.clear();
                                load();
                            } else
                                confirmSave(child, name);
                        });
                    }
                    if (reply.optBoolean("more"))
                        act(rows, R.string.drive_more, () -> {
                            pages.push(offset);
                            offset = reply.optInt("next");
                            load();
                        });
                });
            } catch (Exception e) {
                ui.post(() -> {
                    if (alive() && token == seq) {
                        if ("drive-account".equals(e.getMessage())) {
                            scope = "-";
                            path = "/";
                            pages.clear();
                            offset = 0;
                            introCard.setVisibility(View.VISIBLE);
                            heading.setText(R.string.drive_browse_heading);
                            displayedPath="/"; pageScroll.scrollTo(0,0);
                        }
                        status.setText(why(e));
                    }
                });
            }
        });
    }
    private void confirmSave(String child, String name) {
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(this, dark ? android.R.style.Theme_Material_Dialog_Alert : android.R.style.Theme_Material_Light_Dialog_Alert)
                .setTitle(R.string.drive_save).setMessage(getString(R.string.drive_confirm, name, Store.receiveLabel(this)))
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.drive_save, (d, which) -> startGet(child, name)).show();
        dialog.getButton(android.app.AlertDialog.BUTTON_POSITIVE).setTextColor(ink);
        dialog.getButton(android.app.AlertDialog.BUTTON_NEGATIVE).setTextColor(ink);
    }
    private void startGet(String p, String name) {
        if (!job.isEmpty()) {
            Toast.makeText(this, R.string.drive_busy, Toast.LENGTH_SHORT).show();
            return;
        }
        String expected = scope;
        work.execute(() -> {
            try {
                String id = Api.drive("get", p, expected).getString("id");
                getPreferences(0).edit().putString("download", id).putString("file", name).apply();
                ui.post(() -> {
                    if (!alive())
                        return;
                    job = id;
                    filename = name;
                    jobLabel.setText(getString(R.string.drive_download, name));
                    cancel.setVisibility(View.VISIBLE);
                    if (active)
                        ui.post(poll);
                });
            } catch (Exception e) {
                ui.post(() -> {
                    if (alive())
                        jobLabel.setText(why(e));
                });
            }
        });
    }
    private void poll() {
        String id = job;
        if (!active || id.isEmpty() || !alive())
            return;
        work.execute(() -> {
            try {
                JSONObject r = Api.drive("status", id);
                ui.post(() -> {
                    if (!alive() || !id.equals(job))
                        return;
                    String state = r.optString("state");
                    if ("running".equals(state)) {
                        if (active)
                            ui.postDelayed(poll, 900);
                        return;
                    }
                    job = "";
                    getPreferences(0).edit().remove("download").remove("file").apply();
                    cancel.setVisibility(View.GONE);
                    jobLabel.setText("done".equals(state)
                            ? getString(R.string.drive_done, r.optString("detail"))
                            : why(new Exception(r.optString("detail"))));
                });
            } catch (Exception e) {
                ui.post(() -> {
                    if (alive() && id.equals(job)) {
                        jobLabel.setText(why(e));
                        if ("drive-job-gone".equals(e.getMessage())) {
                            job = "";
                            getPreferences(0).edit().remove("download").remove("file").apply();
                            cancel.setVisibility(View.GONE);
                        } else if (active)
                            ui.postDelayed(poll, 3000);
                    }
                });
            }
        });
    }
}
