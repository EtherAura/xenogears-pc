// The crash report on the screen (xg-wm72t; CrashReport has what it holds). XgActivity starts it
// at the start after a crash, before SDL and the game (a crash at the start would take a dialog
// over the game with it), and ends its own process. This activity runs in a process of its own
// (AndroidManifest.xml, ":report"), as RestartActivity does, and loads no native library. Copy puts
// the report on the clipboard; Share hands it to an app the player picks (the system's chooser);
// Start the game, and Back, start XgActivity again with the intent it was started with. Nothing
// is sent by itself. Plain English, as the app's other Java dialogs (PackCopy).
package io.github.etheraura.xgport;

import android.app.Activity;
import android.app.ApplicationExitInfo;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Parcelable;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

public final class CrashReportActivity extends Activity {
    private static final String TAG = "xenogears";
    private static final String NEXT = "next"; // the intent XgActivity was started with
    private static final String PID = "pid";   // the exit's process
    private static final String TIME = "time"; // and its time
    private String report = "";
    private Button copy;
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
            show.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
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
            ApplicationExitInfo exit = CrashReport.find(this, getIntent().getIntExtra(PID, 0),
                                                        getIntent().getLongExtra(TIME, 0L));
            report = exit != null ? CrashReport.text(this, exit) : "Android no longer has the record of how the app closed.\n";
        } catch (Throwable e) {
            report = "The report could not be made: " + Log.getStackTraceString(e);
        }
        setContentView(layout());
    }

    private View layout() {
        float dp = getResources().getDisplayMetrics().density;
        int pad = Math.round(16 * dp);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        // Edge to edge (the app targets SDK 35 and later): clear of the system bars and cutouts.
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(pad + bars.left, pad + bars.top, pad + bars.right, pad + bars.bottom);
            return WindowInsets.CONSUMED;
        });

        TextView title = new TextView(this);
        title.setText("Xenogears closed unexpectedly last time.");
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20);
        root.addView(title);
        TextView hint = new TextView(this);
        hint.setText("Nothing has been sent. To report the problem, copy or share this report and attach it.");
        hint.setPadding(0, Math.round(4 * dp), 0, Math.round(8 * dp));
        root.addView(hint);

        ScrollView scroll = new ScrollView(this);
        TextView text = new TextView(this);
        text.setText(report);
        text.setTypeface(Typeface.MONOSPACE);
        text.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        text.setTextIsSelectable(true);
        scroll.addView(text);
        root.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout buttons = new LinearLayout(this);
        buttons.setOrientation(LinearLayout.HORIZONTAL);
        buttons.setGravity(Gravity.END);
        copy = button(buttons, "Copy", v -> copy());
        button(buttons, "Share", v -> share());
        Button start = button(buttons, "Start the game", v -> startGame());
        root.addView(buttons);
        start.requestFocus(); // a controller's confirm button starts the game
        return root;
    }

    private Button button(LinearLayout row, String label, View.OnClickListener action) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setOnClickListener(action);
        row.addView(b);
        return b;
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
        startGame(); // the manifest keeps Back on onBackPressed (enableOnBackInvokedCallback false)
    }
}
