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
    private LinearLayout root, workspace, rows, introCard;
    private boolean onlyGuide=true;
    private final Runnable recheck=this::load;
    private ProgressBar loading;
    private ImageView empty;
    private LinearLayout transfer;
    private String lastJobError = "";
    private FrameLayout barFrame;
    private ImageButton refresh;
    private ImageButton tool(LinearLayout bar,int drawable,int label,Runnable click){
        ImageButton b=new ImageButton(this);b.setImageResource(drawable);b.setColorFilter(ink);
        b.setContentDescription(getString(label));b.setOnClickListener(v->click.run());
        android.util.TypedValue ripple=new android.util.TypedValue();
        if(getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless,ripple,true))b.setBackgroundResource(ripple.resourceId);
        if(android.os.Build.VERSION.SDK_INT>=26)b.setTooltipText(getString(label));
        b.setPadding(dp(12),dp(12),dp(12),dp(12));bar.addView(b,new LinearLayout.LayoutParams(dp(48),dp(48)));return b;
    }
    private void notice(String text) {
        if (active && alive()) Toast.makeText(this, text, Toast.LENGTH_LONG).show();
    }

    private void transferState(boolean visible) {
        transfer.setContentDescription(visible ? getString(R.string.drive_download, filename) : null);
        transfer.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    private void pageButton(int label, boolean previous, Runnable click) {
        LinearLayout holder = new LinearLayout(this);
        holder.setGravity(android.view.Gravity.END);
        rows.addView(holder);
        ImageButton button = tool(holder, R.drawable.ic_chevron, label, click);
        boolean rtl = holder.getResources().getConfiguration().getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
        button.setRotation(previous != rtl ? 180f : 0f);
    }

    private ScrollView pageScroll;
    private String displayedPath;
    private String path = "/", scope = "-", job = "", filename = "";
    private int offset, seq;
    private boolean active;
    private final Runnable poll = this::poll;
    private int dp(int n) {
        return Ui.dp(this, n);
    }
    private String rawText(int id) throws java.io.IOException {
        try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.InputStreamReader(
                getResources().openRawResource(id), java.nio.charset.StandardCharsets.UTF_8))) {
            StringBuilder out = new StringBuilder();
            for (String line; (line = r.readLine()) != null;) out.append(line).append('\n');
            return out.length()==0?"":out.substring(0,out.length()-1);
        }
    }
    private String indent4(String s){return "    "+s.replace("\n","\n    ");}
    private void addSetup(LinearLayout parent) {
        try{
            String json="{\n  \"nodeAttrs\": [\n"+indent4(rawText(R.raw.taildrive_node))+
                    "\n  ],\n  \"grants\": [\n"+indent4(rawText(R.raw.taildrive_grant))+",\n"+rawText(R.raw.taildrive_context);
            TextView code=Ui.label(this,json,13,ink);
            code.setTypeface(android.graphics.Typeface.MONOSPACE);
            code.setTextDirection(View.TEXT_DIRECTION_LTR);code.setGravity(android.view.Gravity.LEFT);
            code.setTextIsSelectable(true);
            code.setPadding(dp(4),dp(3),dp(4),dp(3));parent.addView(code);
        }catch(java.io.IOException e){Toast.makeText(this,R.string.drive_json_unavailable,Toast.LENGTH_SHORT).show();}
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
        LinearLayout screen=new LinearLayout(this);screen.setOrientation(LinearLayout.VERTICAL);screen.setBackgroundColor(paper);
        barFrame=new FrameLayout(this);barFrame.setVisibility(View.GONE);screen.addView(barFrame,new LinearLayout.LayoutParams(-1,-2));
        LinearLayout bar=new LinearLayout(this){
            @Override protected void onMeasure(int width,int height){
                int max=Math.min(View.MeasureSpec.getSize(width),dp(620));super.onMeasure(View.MeasureSpec.makeMeasureSpec(max,View.MeasureSpec.EXACTLY),height);
            }
        };
        bar.setGravity(android.view.Gravity.CENTER_VERTICAL);bar.setPadding(dp(8),dp(8),dp(8),dp(6));
        barFrame.addView(bar,new FrameLayout.LayoutParams(-1,-2,android.view.Gravity.CENTER_HORIZONTAL));
        TextView brand = Ui.label(this, getString(R.string.taildrive_group).toUpperCase(Locale.ROOT), 14, ink);
        brand.setTypeface(null, android.graphics.Typeface.BOLD);
        brand.setLetterSpacing(0.09f);
        brand.setPadding(dp(12), 0, dp(8), 0);
        if (android.os.Build.VERSION.SDK_INT >= 28) brand.setAccessibilityHeading(true);
        bar.addView(brand, new LinearLayout.LayoutParams(0,-2,1));
        tool(bar,R.drawable.ic_drive_back,R.string.drive_back,this::up);
        refresh=tool(bar,R.drawable.ic_refresh,R.string.drive_retry,this::load);
        screen.addView(pageScroll,new LinearLayout.LayoutParams(-1,0,1));setContentView(screen);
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
        workspace=new LinearLayout(this);workspace.setOrientation(LinearLayout.VERTICAL);
        workspace.setVisibility(View.GONE);root.addView(workspace);
        loading = new ProgressBar(this, null, android.R.attr.progressBarStyleSmall);
        loading.setIndeterminateTintList(android.content.res.ColorStateList.valueOf(muted));
        loading.setContentDescription(getString(R.string.drive_loading));
        LinearLayout.LayoutParams loadingParams = new LinearLayout.LayoutParams(dp(24), dp(24));
        loadingParams.gravity = android.view.Gravity.CENTER_HORIZONTAL;
        workspace.addView(loading, loadingParams);
        empty = new ImageView(this);
        empty.setImageResource(R.drawable.ic_folder);
        empty.setColorFilter(muted);
        empty.setVisibility(View.GONE);
        LinearLayout.LayoutParams emptyParams = new LinearLayout.LayoutParams(dp(30), dp(30));
        emptyParams.gravity = android.view.Gravity.CENTER_HORIZONTAL;
        emptyParams.topMargin = dp(20);
        workspace.addView(empty, emptyParams);
        transfer = new LinearLayout(this);
        transfer.setGravity(android.view.Gravity.END | android.view.Gravity.CENTER_VERTICAL);
        workspace.addView(transfer);
        ProgressBar downloading = new ProgressBar(this, null, android.R.attr.progressBarStyleSmall);
        downloading.setIndeterminateTintList(android.content.res.ColorStateList.valueOf(muted));
        transfer.addView(downloading, new LinearLayout.LayoutParams(dp(20),dp(20)));
        tool(transfer, R.drawable.ic_drive_cancel, R.string.drive_cancel, () -> {
            String id = job;
            if (!id.isEmpty()) work.execute(() -> {
                try { Api.drive("cancel", id); } catch (Exception e) {
                    ui.post(() -> notice(why(e)));
                }
            });
        });
        transferState(false);
        rows = new LinearLayout(this);
        rows.setOrientation(LinearLayout.VERTICAL);
        workspace.addView(rows);
        introCard = new LinearLayout(this);
        introCard.setOrientation(LinearLayout.VERTICAL);
        introCard.setBackground(shape(16));
        introCard.setPadding(dp(16), dp(12), dp(16), dp(12));
        TextView explanation=Ui.label(this,getString(R.string.drive_setup_link),14,ink);
        introCard.addView(explanation);
        // The address itself is the link, never the surrounding instructions.
        android.text.SpannableString address=new android.text.SpannableString(CONSOLE_URL);
        address.setSpan(new android.text.style.ClickableSpan(){
            @Override public void onClick(View v){openConsole();}
        },0,address.length(),android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        TextView link=Ui.label(this,address,14,ink);link.setLinkTextColor(ink);
        link.setTextDirection(View.TEXT_DIRECTION_LTR);link.setTextIsSelectable(true);
        link.setMovementMethod(android.text.method.LinkMovementMethod.getInstance());
        link.setPadding(0,dp(6),0,dp(10));introCard.addView(link);
        addSetup(introCard);
        LinearLayout.LayoutParams cardParams = new LinearLayout.LayoutParams(-1,-2);
        cardParams.topMargin = dp(20);
        root.addView(introCard,cardParams);
        // Do not flash the first-time instructions before the core has answered.
        introCard.setVisibility(View.GONE);
        workspace.setVisibility(View.VISIBLE);
        barFrame.setVisibility(View.VISIBLE);
        root.setPadding(dp(20),0,dp(20),dp(24));
    }
    private void setGuideMode(boolean guide){
        onlyGuide=guide;
        workspace.setVisibility(guide?View.GONE:View.VISIBLE);barFrame.setVisibility(guide?View.GONE:View.VISIBLE);
        root.setPadding(dp(20),guide?dp(20):0,dp(20),dp(24));
        introCard.setVisibility(guide?View.VISIBLE:View.GONE);
        introCard.setBackground(null);introCard.setPadding(0,0,0,0);
        LinearLayout.LayoutParams lp=(LinearLayout.LayoutParams)introCard.getLayoutParams();
        lp.topMargin=0;introCard.setLayoutParams(lp);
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
        active = true;load();
        if (!job.isEmpty()) {
            transferState(true);
            ui.post(poll);
        }
    }
    @Override
    protected void onPause() {
        active = false;++seq;ui.removeCallbacks(recheck);
        ui.removeCallbacks(poll);
        super.onPause();
    }
    @Override
    protected void onDestroy() {
        super.onDestroy();
        ui.removeCallbacksAndMessages(null);
        work.shutdownNow();
    }
    private static final String CONSOLE_URL = "https://console.tailscale.com/admin/acls/file";
    private void openConsole() {
        try {
            startActivity(new android.content.Intent(android.content.Intent.ACTION_VIEW, android.net.Uri.parse(CONSOLE_URL)));
        } catch (android.content.ActivityNotFoundException | SecurityException e) {
            Toast.makeText(this,getString(R.string.drive_admin_unavailable, CONSOLE_URL),Toast.LENGTH_LONG).show();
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
        ui.removeCallbacks(recheck);
        int token = ++seq;
        String dir = path;
        int at = offset;
        String expected = (dir.equals("/") && at == 0) ? "-" : scope;
        refresh.setEnabled(false);
        if (!dir.equals(displayedPath)) pageScroll.scrollTo(0,0);
        displayedPath=dir;
        rows.removeAllViews();
        loading.setVisibility(View.VISIBLE);
        empty.setVisibility(View.GONE);
        work.execute(() -> {
            try {
                JSONObject reply = Api.drive("list", dir, String.valueOf(at), expected);
                JSONArray arr = reply.getJSONArray("items");
                ui.post(() -> {
                    if (!alive() || token != seq)
                        return;
                    if(onlyGuide)setGuideMode(false);
                    refresh.setEnabled(true);scope = reply.optString("scope", "-");
                    rows.removeAllViews();
                    loading.setVisibility(View.GONE);
                    empty.setImageResource(R.drawable.ic_folder);
                    empty.setContentDescription(getString(dir.equals("/") ? R.string.drive_root_empty : R.string.drive_empty));
                    empty.setVisibility(arr.length() == 0 ? View.VISIBLE : View.GONE);
                    if (!pages.isEmpty())
                        pageButton(R.string.drive_prev, true, () -> {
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
                        android.graphics.drawable.Drawable icon = getDrawable(folder ? R.drawable.ic_folder : R.drawable.ic_drive_file).mutate();
                        icon.setTint(muted); icon.setBounds(0,0,dp(20),dp(20));
                        android.graphics.drawable.Drawable arrow=getDrawable(folder?R.drawable.ic_chevron:R.drawable.ic_download).mutate();
                        arrow.setTint(muted);arrow.setBounds(0,0,dp(18),dp(18));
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
                        LinearLayout.LayoutParams divider=new LinearLayout.LayoutParams(-1,1);divider.setMarginStart(dp(36));rows.addView(rule,divider);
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
                        pageButton(R.string.drive_more, false, () -> {
                            pages.push(offset);
                            offset = reply.optInt("next");
                            load();
                        });
                });
            } catch (Exception e) {
                ui.post(() -> {
                    if (alive() && token == seq) {
                        loading.setVisibility(View.GONE);
                        refresh.setEnabled(true);String why=e.getMessage();
                        if(DriveSetup.guideOnError(why,onlyGuide)){
                            scope="-";path="/";pages.clear();offset=0;
                            setGuideMode(true);pageScroll.scrollTo(0,0);displayedPath="/";
                            if(active)ui.postDelayed(recheck,8000);
                            return;
                        }
                        if(onlyGuide)setGuideMode(false);
                        notice(why(e));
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
                    lastJobError = "";
                    transferState(true);
                    if (active)
                        ui.post(poll);
                });
            } catch (Exception e) {
                ui.post(() -> {
                    notice(why(e));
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
                    lastJobError = "";
                    if ("running".equals(state)) {
                        if (active)
                            ui.postDelayed(poll, 900);
                        return;
                    }
                    job = "";
                    getPreferences(0).edit().remove("download").remove("file").apply();
                    transferState(false);
                    notice("done".equals(state)
                            ? getString(R.string.drive_done, r.optString("detail"))
                            : why(new Exception(r.optString("detail"))));
                });
            } catch (Exception e) {
                ui.post(() -> {
                    if (alive() && id.equals(job)) {
                        String message = why(e);
                        if (!message.equals(lastJobError)) notice(message);
                        lastJobError = message;
                        if ("drive-job-gone".equals(e.getMessage())) {
                            job = "";
                            getPreferences(0).edit().remove("download").remove("file").apply();
                            transferState(false);
                        } else if (active)
                            ui.postDelayed(poll, 3000);
                    }
                });
            }
        });
    }
}
