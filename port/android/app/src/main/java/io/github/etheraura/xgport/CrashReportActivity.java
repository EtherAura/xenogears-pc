// The crash report on the screen (xg-wm72t; CrashReport has what it holds). XgActivity starts it
// at the start after a crash, before SDL and the game (a crash at the start would take a dialog
// over the game with it), and ends its own process. This activity runs in a process of its own
// (AndroidManifest.xml, ":report"), as RestartActivity does, and loads no native library. The
// player can also ask for it, crash or none (REPORT: the launcher icon's Report a problem, xg-kj77p,
// or the game menu's, XgActivity.reportProblem), which shows CrashReport.overview instead of one
// exit's report. Copy puts the report on the clipboard; Share hands it to an app the player picks
// (the system's chooser); Report form copies it and opens the bug report form in the browser, for
// the player to paste it there; Newest release opens the newest release's page in the browser (a
// start that crashes every time never reaches the game's own update note: xg-sowdm); Start the
// game, and Back, start XgActivity again with the intent it was started with (Back closes the
// report asked for instead; its Start the game starts the game, or brings back the one running).
// Nothing is sent by itself. Plain English, as the app's other Java dialogs (PackCopy).
//
// In the game's look (MenuLook, xg-yop1v): the menu's windows on black, the title and the report in
// two, the choices in a third, beside those in landscape and under them upright, with the pointer
// at the chosen one (Start the game at first: a controller's A starts the game); L1 and R1 scroll
// the report.
package io.github.etheraura.xgport;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcelable;
import android.text.Selection;
import android.text.Spannable;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.List;

public final class CrashReportActivity extends Activity {
    private static final String TAG = "xenogears";
    private static final String NEXT = "next"; // the intent XgActivity was started with
    private static final String PID = "pid";   // the exit's process
    private static final String TIME = "time"; // and its time
    // The player asked for it (the launcher icon's Report a problem: CrashReport.publishShortcut,
    // xg-kj77p): the overview, no crash needed. A launcher starts a shortcut in a cleared task of its
    // own, so the shortcut names this activity, whose task is the report's alone, never the game's (a
    // running game's task would be cleared, which ends the game).
    static final String REPORT = "io.github.etheraura.xgport.action.REPORT";
    // The newest release's page, where its downloads are (the update check's repository:
    // port/src/update/update_check.h UPDATE_DEFAULT_URL).
    private static final String NEWEST_RELEASE = "https://github.com/EtherAura/xenogears-pc/releases/latest";
    // The bug report form. Its address can fill in its text fields, each by its id in the form
    // (.github/ISSUE_TEMPLATE/bug_report.yml; tools/test_report_form.py checks the ones used here).
    private static final String BUG_FORM = "https://github.com/EtherAura/xenogears-pc/issues/new";
    static final String FORM = "form"; // that address as the game's menu filled it in (XgActivity.reportProblem)
    private String report = "";
    private MenuLook.Menu menu;
    private LinearLayout body, page, choices; // arranged for the screen's shape (arrange)
    private TextView reportText, copy, form, release;
    private boolean starting;

    /** XgActivity's start: true when the report of a crash not offered yet has been started
     *  (XgActivity then ends without SDL); false when there is none, or anything here failed (the
     *  game starts as it would have). */
    static boolean offer(Activity game) {
        try {
            ApplicationExitInfo exit = CrashReport.pending(game);
            if (exit == null) return false;
            CrashReport.offered(game, exit); // once, whatever happens next
            Intent show = new Intent(game, CrashReportActivity.class);
            show.putExtra(NEXT, new Intent(game.getIntent()));
            show.putExtra(PID, exit.getPid());
            show.putExtra(TIME, exit.getTimestamp());
            // In a cleared task, as XgActivity.reportProblem: a report screen still open would only come to the
            // front, with the crash before this one.
            show.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            game.startActivity(show);
            Log.i(TAG, "crash report: process " + exit.getPid() + " (" + exit.getProcessName() + ") ended with reason "
                       + exit.getReason() + " at " + exit.getTimestamp() + "; the report first, then the game");
            return true;
        } catch (Throwable e) {
            Log.w(TAG, "crash report: none shown", e);
            return false;
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        try {
            if (asked()) {
                report = CrashReport.overview(this);
            } else {
                ApplicationExitInfo exit = CrashReport.find(this, getIntent().getIntExtra(PID, 0),
                                                            getIntent().getLongExtra(TIME, 0L));
                report = exit != null ? CrashReport.text(this, exit) : "Android no longer has the record of how the app closed.\n";
            }
        } catch (Throwable e) {
            report = "The report could not be made: " + Log.getStackTraceString(e);
        }
        getWindow().getDecorView().setBackgroundColor(Color.BLACK);
        setContentView(layout());
        // The report holds the focus from the start, its cursor at its start (the focus put it at its
        // end, which the scroll would show): a key pressed after a touch then leaves touch mode without
        // giving a view the focus, which would spend the key (MenuLook).
        reportText.requestFocus();
        Selection.setSelection((Spannable) reportText.getText(), 0);
    }

    /** The screen turned (the manifest keeps the activity): the same views arranged for its shape, so
     *  the chosen entry, the report's place and its selection stay. */
    @Override
    public void onConfigurationChanged(Configuration changed) {
        super.onConfigurationChanged(changed);
        arrange();
    }

    private boolean asked() {
        return REPORT.equals(getIntent().getAction());
    }

    /** The game's process runs now (the report asked for while it plays). */
    private boolean gameRunning() {
        ActivityManager am = getSystemService(ActivityManager.class);
        List<ActivityManager.RunningAppProcessInfo> running = am != null ? am.getRunningAppProcesses() : null;
        for (int i = 0; running != null && i < running.size(); i++) {
            if (getPackageName().equals(running.get(i).processName)) return true;
        }
        return false;
    }

    private View layout() {
        int edge = MenuLook.dp(this, 12);
        int gap = MenuLook.dp(this, 8);
        body = new LinearLayout(this);
        body.setBackgroundColor(Color.BLACK);
        // Edge to edge (the app targets SDK 35 and later): clear of the system bars and cutouts.
        body.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(edge + bars.left, edge + bars.top, edge + bars.right, edge + bars.bottom);
            return WindowInsets.CONSUMED;
        });
        page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        body.addView(page);

        LinearLayout head = MenuLook.window(this);
        head.addView(MenuLook.text(this, asked() ? "Report a problem" : "Xenogears closed unexpectedly last time.", 18));
        TextView hint = MenuLook.text(this, asked()
            ? "How the app last closed, and the game's newest log. Nothing has been sent. Report form copies this "
              + "report and opens the public bug form: sign in to GitHub (an account is free) and paste it into "
              + "Output. Newest release opens the newest version's page."
            : "Nothing has been sent. Report form copies this report and opens the public bug form: sign in to GitHub "
              + "(an account is free) and paste it into Output. A newer version may already fix it: Newest release "
              + "opens its page.", 14);
        hint.setPadding(0, MenuLook.dp(this, 6), 0, 0);
        head.addView(hint);
        page.addView(head, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                                         LinearLayout.LayoutParams.WRAP_CONTENT));

        // The report: small, without the shadow, in a window of its own with a narrower edge.
        LinearLayout sheet = MenuLook.window(this);
        sheet.setPadding(edge, edge, edge, edge);
        ScrollView scroll = MenuLook.scroll(this);
        TextView text = new TextView(this);
        text.setText(report);
        text.setTypeface(Typeface.MONOSPACE);
        text.setTextColor(MenuLook.TEXT);
        text.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        text.setTextIsSelectable(true);
        text.setHighlightColor(MenuLook.SELECTION);
        text.setDefaultFocusHighlightEnabled(false);
        text.setPaddingRelative(0, 0, MenuLook.dp(this, 8), 0); // clear of the scroll bar
        scroll.addView(text);
        reportText = text;
        sheet.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                                            LinearLayout.LayoutParams.MATCH_PARENT));
        LinearLayout.LayoutParams sheetAt = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        sheetAt.topMargin = gap;
        page.addView(sheet, sheetAt);

        menu = new MenuLook.Menu(this);
        copy = menu.add("Copy", this::copy);
        menu.add("Share", this::share);
        form = menu.add("Report form", this::openForm);
        release = menu.add("Newest release", this::openRelease);
        menu.add(asked() && gameRunning() ? "Back to the game" : "Start the game", this::startGame);
        menu.choose(menu.size() - 1); // Start the game: a controller's A starts it
        menu.scrolls(scroll);
        menu.back(this::onBackPressed);
        choices = MenuLook.window(this);
        choices.addView(menu.view());
        body.addView(choices);
        arrange();
        return body;
    }

    /** The choices beside the title and the report in landscape, where they need the screen's whole
     *  height, and under them upright. */
    private void arrange() {
        boolean wide = getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE;
        int gap = MenuLook.dp(this, 8);
        body.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        int fill = LinearLayout.LayoutParams.MATCH_PARENT, wrap = LinearLayout.LayoutParams.WRAP_CONTENT;
        page.setLayoutParams(wide ? new LinearLayout.LayoutParams(0, fill, 1f)
                                  : new LinearLayout.LayoutParams(fill, 0, 1f));
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(wide ? wrap : fill, wrap);
        if (wide) {
            at.leftMargin = gap;
            at.gravity = Gravity.BOTTOM;
        } else {
            at.topMargin = gap;
        }
        choices.setLayoutParams(at);
    }

    /** The menu's keys (MenuLook.Menu: up and down, A, B, L1 and R1); Back stays Android's
     *  (onBackPressed). */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() != KeyEvent.KEYCODE_BACK && menu != null && menu.key(event)) return true;
        return super.dispatchKeyEvent(event);
    }

    private void copy() {
        ClipboardManager clipboard = getSystemService(ClipboardManager.class);
        if (clipboard == null) return;
        // Android 13 and later show that the clipboard changed themselves.
        clipboard.setPrimaryClip(ClipData.newPlainText("Xenogears crash report", report));
        copy.setText("Copied");
    }

    private void share() {
        Intent send = new Intent(Intent.ACTION_SEND);
        send.setType("text/plain");
        send.putExtra(Intent.EXTRA_SUBJECT, "Xenogears crash report");
        send.putExtra(Intent.EXTRA_TEXT, report);
        try {
            startActivity(Intent.createChooser(send, "Share the crash report"));
        } catch (Exception e) {
            Log.w(TAG, "crash report: no share: " + e);
        }
    }

    /** The bug report form, for the report just copied: an address has no room for it. */
    private void openForm() {
        copy();
        open(formAddress(), "the bug report form", form);
    }

    /** The form's address: the game's, which has all it knows filled in, else (after a crash, or from the
     *  launcher's icon) one with the app and the device. */
    private Uri formAddress() {
        String filled = getIntent().getStringExtra(FORM);
        if (filled != null && filled.startsWith(BUG_FORM)) return Uri.parse(filled);
        return Uri.parse(BUG_FORM).buildUpon()
                  .appendQueryParameter("template", "bug_report.yml")
                  .appendQueryParameter("commit", CrashReport.version(this) + " (android)")
                  .appendQueryParameter("system", Build.MANUFACTURER + " " + Build.MODEL + ", Android "
                                                  + Build.VERSION.RELEASE)
                  .build();
    }

    private void openRelease() {
        open(Uri.parse(NEWEST_RELEASE), "the newest release's page", release);
    }

    /** A page in the browser; the report stays, for its copy. */
    private void open(Uri address, String what, TextView entry) {
        Intent show = new Intent(Intent.ACTION_VIEW, address);
        show.addCategory(Intent.CATEGORY_BROWSABLE);
        try {
            startActivity(show);
            Log.i(TAG, "crash report: " + what + " opened");
        } catch (Exception e) {
            Log.w(TAG, "crash report: no browser for " + what + ": " + e);
            entry.setText("No browser found");
        }
    }

    private void startGame() {
        if (starting) return;
        starting = true;
        // The untyped getParcelableExtra, its type checked after, as androidx IntentCompat reads an
        // extra on Android 13 (its platform's typed one is used from 14 on).
        @SuppressWarnings("deprecation")
        Parcelable saved = getIntent().getParcelableExtra(NEXT);
        Intent next = saved instanceof Intent ? (Intent) saved : new Intent(this, XgActivity.class);
        // Its own task (XgActivity is singleInstance), which XgActivity's finish ended. Not
        // CLEAR_TASK: a game started meanwhile from the launcher is brought to the front, not made
        // again in its process (which SDL ends, XgActivity.onCreate).
        next.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Log.i(TAG, "crash report: starting the game");
        startActivity(next);
        finishAndRemoveTask();
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        // The manifest keeps Back on onBackPressed (enableOnBackInvokedCallback false). The report
        // asked for closes, back to where the player was; the one owed after a crash starts the game
        // that start was for.
        if (asked()) {
            finishAndRemoveTask();
        } else {
            startGame();
        }
    }
}
