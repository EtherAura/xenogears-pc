// The crash report (xg-wm72t, GitHub xenogears-pc #16): players have no logcat, and a crash at the
// start left them nothing to send. At each start XgActivity asks Android how the app's processes
// ended (ApplicationExitInfo, which the system keeps across starts) and, for a crash or an ANR it
// has not offered yet, shows this report before SDL and the game start (CrashReportActivity). It
// holds the app and the device, the exit, the crash and the game's log of that run. Nothing is
// sent anywhere: the player copies or shares it.
//
// Which exits (reported): the newest native crash, Java crash or ANR of any of the app's processes,
// or of the game's own process an end that looked like one to the player (a start that failed and
// ended itself with a status other than 0, a kill while on the screen: xg-kj77p), newer than the
// last one offered (OFFERED, so each is offered once) and than this version's install (a crash of
// an earlier version has another version's log, or none). The report's own process (":report") is
// left out: a report that crashed would be offered again at every start.
//
// The same report without a crash (overview): the launcher icon's shortcut, Report a problem
// (publishShortcut), shows the newest exits Android keeps, whatever they were, and the game's
// newest log, for a player whose game closes in a way none of the above catches.
//
// The crash: a native crash's tombstone (Tombstone); a Java crash's exception, which Android does
// not keep (its trace is empty), so keepJavaCrashes writes it to JAVA_CRASH; an ANR's trace, its
// start. The log: the loader writes the game's stderr to logs/last-run.log in the external files
// folder (the internal one when there is none), and first moves the logs of the two runs before it to
// previous-run.log and older-run.log (port/android/loader/runlog.h). XgActivity shows the report
// before the loader runs at that start, so the crashed run's log is still last-run.log then. A version
// before kept its logs in the files folder itself, and the first start after the update moves them:
// until then the crashed run's is still there. So both places are looked at (logFiles): the file whose
// first line names the exit's pid is the one shown, wherever it is, and none when no file's does.
package io.github.etheraura.xgport;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.Process;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

final class CrashReport {
    private static final String PREFS = "xgport"; // XgActivity's
    private static final String OFFERED = "crashOffered"; // the newest exit offered: its timestamp
    private static final String REPORT_PROCESS = ":report"; // AndroidManifest.xml, CrashReportActivity
    private static final String JAVA_CRASH = "java-crash.txt"; // in the internal files folder
    private static final int EXITS = 16;          // the newest exits looked at
    private static final int LOG_HEAD = 40;       // lines of the log's start (the loader's, the GPU's)
    private static final int LOG_TAIL = 150;      // and of its end
    private static final int LINE_MAX = 240;      // characters of a log line
    private static final int FRAMES_MAX = 64;     // of the crashing thread's backtrace
    private static final int TRACE_MAX = 16 << 10; // characters of a Java crash's or an ANR's trace
    private static final int TRACE_LINES = 250;
    private static final int TOMBSTONE_MAX = 32 << 20;
    private static final Pattern LOG_FIRST_LINE = Pattern.compile("^xenogears log: process (\\d+)\\b");
    private static final String LOGS = "logs"; // the logs' folder in the files folder
    private static final String[] RUNS = {"last-run", "previous-run", "older-run"}; // their names, the newest first

    private CrashReport() {
    }

    // ---- which exit -----------------------------------------------------------------------------

    /** Whether an exit looked like a crash to the player: a crash or an ANR of any of the app's
     *  processes; and of the game's own process (xg-kj77p, GitHub #16, where a Pixel 10a's game
     *  closed at every start and no report came), an end of its own with a status other than 0 (a
     *  start that failed: port/android/loader/xgloader.c ended; a quit is 0, and EXPLAINED, a failure
     *  the game showed its own message for, is not one either), a start that failed to
     *  initialise, and a kill while on the screen: for low memory, for too much of a resource, or by
     *  a signal other than the one the engine change's restart sends it (RestartActivity, restarted).
     *  A kill while in the background, a force stop, an update and the like are not. */
    static boolean reported(Context context, ApplicationExitInfo exit) {
        int reason = exit.getReason();
        if (reason == ApplicationExitInfo.REASON_CRASH_NATIVE || reason == ApplicationExitInfo.REASON_CRASH
            || reason == ApplicationExitInfo.REASON_ANR) {
            return true;
        }
        if (!context.getPackageName().equals(exit.getProcessName())) return false; // the game's own process only
        switch (reason) {
        case ApplicationExitInfo.REASON_EXIT_SELF:
            return exit.getStatus() != 0 && exit.getStatus() != EXPLAINED;
        case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE:
            return true;
        case ApplicationExitInfo.REASON_LOW_MEMORY:
        case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE:
            return onScreen(exit);
        case ApplicationExitInfo.REASON_SIGNALED:
            return onScreen(exit) && !restarted(context, exit);
        default:
            return false;
        }
    }

    /** The game's status after a failure it told the player about in a message of its own (a GPU that cannot
     *  run it: port/src/main.c MAIN_EXPLAINED): no report for that one, which would only repeat it. */
    private static final int EXPLAINED = 3;

    /** The process was on the screen when it ended (its importance then: foreground or visible). */
    private static boolean onScreen(ApplicationExitInfo exit) {
        return exit.getImportance() <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE;
    }

    /** RestartActivity ends the game's process for a change of engine (a kill, which Android keeps as
     *  REASON_SIGNALED): it names the process here first (restarting), and that exit is no crash. */
    private static final String RESTARTED = "restartedPid";

    static void restarting(Context context, int pid) {
        prefs(context).edit().putInt(RESTARTED, pid).commit(); // commit: the kill comes right after
    }

    private static boolean restarted(Context context, ApplicationExitInfo exit) {
        return prefs(context).getInt(RESTARTED, 0) == exit.getPid();
    }

    /** The app's processes (any of them) whose exits looked like crashes (reported), as decimal
     *  numbers separated by commas, "none" for not one; null when the system says nothing. The game's
     *  GPU setup reads it (XG_ANDROID_CRASHED, port/src/gpu/vk_safestart.c): a start that died in its
     *  setup leaves a marker naming its process, and only a marker of one of these makes the next
     *  start a safe start; another process's was ended (swept away, stopped by the system). */
    static String crashedProcesses(Context context) {
        ActivityManager am = context.getSystemService(ActivityManager.class);
        if (am == null) return null;
        StringBuilder pids = new StringBuilder();
        for (ApplicationExitInfo exit : am.getHistoricalProcessExitReasons(context.getPackageName(), 0, EXITS)) {
            if (!reported(context, exit)) continue;
            if (pids.length() > 0) pids.append(',');
            pids.append(exit.getPid());
        }
        return pids.length() > 0 ? pids.toString() : "none";
    }

    /** The exit a report is owed for, or null. */
    static ApplicationExitInfo pending(Context context) {
        ActivityManager am = context.getSystemService(ActivityManager.class);
        if (am == null) return null;
        long since = Math.max(prefs(context).getLong(OFFERED, 0L), installed(context));
        String own = context.getPackageName() + REPORT_PROCESS;
        ApplicationExitInfo newest = null;
        for (ApplicationExitInfo exit : am.getHistoricalProcessExitReasons(context.getPackageName(), 0, EXITS)) {
            if (!reported(context, exit) || exit.getTimestamp() <= since || own.equals(exit.getProcessName())) continue;
            if (newest == null || exit.getTimestamp() > newest.getTimestamp()) newest = exit;
        }
        return newest;
    }

    /** The exit is offered: not again. Written before the report starts (commit: this process ends
     *  right after, XgActivity). */
    static void offered(Context context, ApplicationExitInfo exit) {
        prefs(context).edit().putLong(OFFERED, exit.getTimestamp()).commit();
    }

    /** The exit of process pid at time, as Android still keeps it; null when it does not. */
    static ApplicationExitInfo find(Context context, int pid, long time) {
        ActivityManager am = context.getSystemService(ActivityManager.class);
        if (am == null || pid <= 0) return null;
        for (ApplicationExitInfo exit : am.getHistoricalProcessExitReasons(context.getPackageName(), pid, 0)) {
            if (exit.getTimestamp() == time) return exit;
        }
        return null;
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    private static long installed(Context context) {
        try {
            return context.getPackageManager().getPackageInfo(context.getPackageName(), 0).lastUpdateTime;
        } catch (Exception e) {
            return 0L;
        }
    }

    // ---- a Java crash's exception ---------------------------------------------------------------

    private static boolean catching;

    /** Each uncaught exception of this process written to JAVA_CRASH ("process PID, thread NAME",
     *  then its stack), then handed on to the handler before (Android's, which ends the process). */
    static synchronized void keepJavaCrashes(Context context) {
        if (catching) return;
        catching = true;
        File file = new File(context.getFilesDir(), JAVA_CRASH);
        Thread.UncaughtExceptionHandler next = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(file), StandardCharsets.UTF_8))) {
                w.println("process " + Process.myPid() + ", thread " + thread.getName());
                error.printStackTrace(w);
            } catch (Throwable ignored) {
                // the crash goes on to Android's handler all the same
            }
            if (next != null) next.uncaughtException(thread, error);
        });
    }

    // ---- the report -----------------------------------------------------------------------------

    static String text(Context context, ApplicationExitInfo exit) {
        StringBuilder out = new StringBuilder("Xenogears crash report\n\n");
        app(context, out);
        device(out);
        out.append("Exit: ");
        exitLine(exit, out);
        out.append('\n');
        String description = exit.getDescription();
        if (description != null && !description.isEmpty()) {
            out.append("Description: ").append(cut(description, 1000)).append('\n');
        }
        out.append('\n');
        try {
            if (exit.getReason() == ApplicationExitInfo.REASON_CRASH_NATIVE) {
                nativeCrash(exit, out);
            } else if (exit.getReason() == ApplicationExitInfo.REASON_CRASH) {
                javaCrash(context, exit, out);
            } else if (exit.getReason() == ApplicationExitInfo.REASON_ANR) {
                anr(exit, out);
            } else if (exit.getReason() == ApplicationExitInfo.REASON_EXIT_SELF) {
                out.append("The game stopped by itself after an error: its log below says why.\n");
            } else {
                out.append("Android ended the game while it was on the screen.\n");
            }
        } catch (Throwable e) {
            out.append("(the crash's trace could not be read: ").append(e).append(")\n");
        }
        out.append('\n');
        try {
            log(context, exit, out);
        } catch (Throwable e) {
            out.append("(the log could not be read: ").append(e).append(")\n");
        }
        return out.toString();
    }

    /** The report a player asks for (the launcher icon's Report a problem, xg-kj77p): whether or not
     *  anything crashed, the app and the device, the newest exits of the app's processes as Android
     *  keeps them, and the game's newest log (the run on now, or the last one). */
    static String overview(Context context) {
        StringBuilder out = new StringBuilder("Xenogears report\n\n");
        app(context, out);
        device(out);
        out.append('\n');
        try {
            exits(context, out);
        } catch (Throwable e) {
            out.append("(the exits could not be read: ").append(e).append(")\n");
        }
        out.append('\n');
        ApplicationExitInfo owed = null;
        try {
            owed = pending(context);
        } catch (Throwable e) {
            out.append("(the crash owed could not be read: ").append(e).append(")\n");
        }
        if (owed != null) {
            // The crash the next start would have offered, in full (its trace and its run's log),
            // offered here instead.
            offered(context, owed);
            out.append("The newest crash in full:\n\n").append(text(context, owed));
            return out.toString();
        }
        try {
            newestLog(context, out);
        } catch (Throwable e) {
            out.append("(the log could not be read: ").append(e).append(")\n");
        }
        return out.toString();
    }

    private static final int OVERVIEW_EXITS = 8;
    private static final String SHORTCUT = "report";

    /** The launcher icon's Report a problem (touch and hold the icon): a shortcut to the report the
     *  player asks for (CrashReportActivity.REPORT), published by the app at each start
     *  (XgActivity.onCreate, before the game, so a game that dies at once has it from its first
     *  start) and left alone when it is there already. A dynamic shortcut, not one in the manifest:
     *  a manifest shortcut names its package as written (a test copy's has a suffix), and a launcher
     *  starts either in a cleared task, which is why it opens the report and never the game. */
    static void publishShortcut(Context context) {
        try {
            ShortcutManager shortcuts = context.getSystemService(ShortcutManager.class);
            if (shortcuts == null) return;
            String label = context.getString(R.string.shortcut_report_long);
            for (ShortcutInfo have : shortcuts.getDynamicShortcuts()) {
                if (SHORTCUT.equals(have.getId()) && have.getLongLabel() != null
                    && label.contentEquals(have.getLongLabel())) {
                    return;
                }
            }
            Intent report = new Intent(CrashReportActivity.REPORT).setClass(context, CrashReportActivity.class);
            ShortcutInfo info = new ShortcutInfo.Builder(context, SHORTCUT)
                                    .setShortLabel(context.getString(R.string.shortcut_report_short))
                                    .setLongLabel(label)
                                    .setIcon(Icon.createWithResource(context, R.mipmap.ic_launcher))
                                    .setIntent(report)
                                    .build();
            shortcuts.setDynamicShortcuts(List.of(info));
        } catch (Throwable e) {
            android.util.Log.w("xenogears", "crash report: no Report a problem shortcut: " + e);
        }
    }

    private static void exits(Context context, StringBuilder out) {
        ActivityManager am = context.getSystemService(ActivityManager.class);
        List<ApplicationExitInfo> list = am != null
            ? am.getHistoricalProcessExitReasons(context.getPackageName(), 0, OVERVIEW_EXITS) : null;
        if (list == null || list.isEmpty()) {
            out.append("How the app last closed: Android keeps no record.\n");
            return;
        }
        out.append("How the app last closed (newest first):\n");
        for (ApplicationExitInfo exit : list) {
            out.append("- ");
            exitLine(exit, out);
            if (reported(context, exit)) out.append(" [looks like a crash]");
            out.append('\n');
            String description = exit.getDescription();
            if (description != null && !description.isEmpty()) {
                out.append("  ").append(cut(description.replace('\n', ' '), 300)).append('\n');
            }
        }
    }

    /** The game process's newest log, the first there is of logFiles: last-run.log (the running game's
     *  when it runs now). */
    private static void newestLog(Context context, StringBuilder out) throws IOException {
        for (File file : logFiles(context, context.getPackageName())) {
            if (file.isFile()) {
                logLines(file, "The game's newest log", out);
                return;
            }
        }
        out.append("No log of the game is kept yet: it has not started since this version was installed.\n");
    }

    private static void device(StringBuilder out) {
        out.append("Device: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL);
        if (Build.VERSION.SDK_INT >= 31) {
            if (!Build.SOC_MODEL.isEmpty() && !Build.UNKNOWN.equals(Build.SOC_MODEL)) {
                out.append(", chip ").append(Build.SOC_MANUFACTURER).append(' ').append(Build.SOC_MODEL);
            }
        } else {
            // Android 11 names no chip (Build.SOC_MODEL is Android 12's): the board and the
            // hardware's names, which usually say it ("msm8996", "qcom").
            out.append(", board ").append(Build.BOARD).append(", hardware ").append(Build.HARDWARE);
        }
        out.append('\n');
        out.append("Android: ").append(Build.VERSION.RELEASE).append(" (SDK ").append(sdk()).append("), security patch ")
           .append(Build.VERSION.SECURITY_PATCH).append(", build ").append(Build.ID).append('\n');
    }

    /** The app's version as a player knows it ("2026.12.24.0" in a release). */
    static String version(Context context) {
        try {
            return context.getPackageManager().getPackageInfo(context.getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "version unknown";
        }
    }

    private static void app(Context context, StringBuilder out) {
        out.append("App: ");
        try {
            PackageInfo info = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            out.append(info.versionName).append(" (").append(info.getLongVersionCode()).append(')');
        } catch (Exception e) {
            out.append("version unknown");
        }
        String libraries = context.getApplicationInfo().nativeLibraryDir; // .../lib/<abi>
        String abi = libraries != null ? new File(libraries).getName() : "";
        out.append(", ").append("arm64".equals(abi) ? "arm64-v8a" : abi.isEmpty() ? "ABI unknown" : abi).append('\n');
    }

    /** "37" or "37.1" (Android 16 and later have minor versions). */
    private static String sdk() {
        if (Build.VERSION.SDK_INT >= 36) {
            int minor = Build.getMinorSdkVersion(Build.VERSION.SDK_INT_FULL);
            if (minor > 0) return Build.VERSION.SDK_INT + "." + minor;
        }
        return String.valueOf(Build.VERSION.SDK_INT);
    }

    /** How an exit is named: "native crash, DATE TIME UTC, process NAME (pid N)", with its
     *  status where it says something (an exit's code, a signal's number) and when it was not on the
     *  screen. */
    private static void exitLine(ApplicationExitInfo exit, StringBuilder out) {
        int reason = exit.getReason();
        out.append(reason(reason));
        if (reason == ApplicationExitInfo.REASON_EXIT_SELF) {
            out.append(" (status ").append(exit.getStatus())
               .append(exit.getStatus() == EXPLAINED ? ": after a message saying why" : "").append(')');
        } else if (reason == ApplicationExitInfo.REASON_SIGNALED || reason == ApplicationExitInfo.REASON_CRASH_NATIVE) {
            out.append(" (signal ").append(exit.getStatus()).append(')');
        }
        out.append(", ").append(utc(exit.getTimestamp())).append(", process ").append(exit.getProcessName())
           .append(" (pid ").append(exit.getPid()).append(')');
        if (!onScreen(exit)) out.append(", in the background");
    }

    private static String reason(int reason) {
        switch (reason) {
        case ApplicationExitInfo.REASON_CRASH_NATIVE: return "native crash";
        case ApplicationExitInfo.REASON_CRASH: return "Java crash";
        case ApplicationExitInfo.REASON_ANR: return "not responding (ANR)";
        case ApplicationExitInfo.REASON_EXIT_SELF: return "ended itself";
        case ApplicationExitInfo.REASON_SIGNALED: return "killed by a signal";
        case ApplicationExitInfo.REASON_LOW_MEMORY: return "killed for low memory";
        case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE: return "killed for using too much of a resource";
        case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE: return "failed to start";
        case ApplicationExitInfo.REASON_USER_REQUESTED: return "stopped (force stop)";
        case ApplicationExitInfo.REASON_USER_STOPPED: return "stopped by the user";
        case ApplicationExitInfo.REASON_PERMISSION_CHANGE: return "ended for a permission change";
        case ApplicationExitInfo.REASON_DEPENDENCY_DIED: return "ended when something it used died";
        case ApplicationExitInfo.REASON_FREEZER: return "ended while frozen";
        case ApplicationExitInfo.REASON_PACKAGE_STATE_CHANGE: return "ended for a change of the app's state";
        case ApplicationExitInfo.REASON_PACKAGE_UPDATED: return "ended for an update";
        case ApplicationExitInfo.REASON_OTHER: return "ended by the system";
        default: return "reason " + reason;
        }
    }

    private static String utc(long millis) {
        return DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss 'UTC'", Locale.ROOT).withZone(ZoneOffset.UTC)
                                .format(Instant.ofEpochMilli(millis));
    }

    private static String cut(String s, int max) {
        return s.length() <= max ? s : s.substring(0, max) + " [...]";
    }

    private static void nativeCrash(ApplicationExitInfo exit, StringBuilder out) throws IOException {
        byte[] tombstone = readAll(exit.getTraceInputStream(), TOMBSTONE_MAX);
        if (tombstone == null) {
            // Android 11 hands an app no tombstone (ApplicationExitInfo's native crash trace is
            // Android 12's): the exit above and the log below are the report.
            out.append(Build.VERSION.SDK_INT < 31 ? "No tombstone: Android 11 gives an app none.\n"
                                                  : "No tombstone: Android kept no trace of this crash.\n");
            return;
        }
        try {
            Tombstone.describe(tombstone, out, FRAMES_MAX);
        } catch (IllegalArgumentException e) {
            out.append("(the tombstone could not be read further: ").append(e.getMessage()).append(")\n");
        }
    }

    private static void javaCrash(Context context, ApplicationExitInfo exit, StringBuilder out) throws IOException {
        String trace = traceText(exit.getTraceInputStream());
        if (trace != null && !trace.isBlank()) {
            out.append("Trace:\n").append(trace);
            return;
        }
        File kept = new File(context.getFilesDir(), JAVA_CRASH);
        String text = kept.isFile() ? traceText(new FileInputStream(kept)) : null;
        if (text != null && text.startsWith("process " + exit.getPid() + ",")) {
            out.append("Exception:\n").append(text);
        } else {
            out.append("No stack trace of this crash was kept.\n");
        }
    }

    private static void anr(ApplicationExitInfo exit, StringBuilder out) throws IOException {
        String trace = traceText(exit.getTraceInputStream());
        if (trace == null || trace.isBlank()) {
            out.append("No trace: Android kept none.\n");
            return;
        }
        out.append("Trace (its start):\n").append(trace);
    }

    /** At most TRACE_LINES lines and TRACE_MAX characters of a text trace, ending in a newline; null for none. */
    private static String traceText(InputStream in) throws IOException {
        if (in == null) return null;
        StringBuilder text = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8))) {
            String line;
            int lines = 0;
            while ((line = r.readLine()) != null) {
                if (lines == TRACE_LINES || text.length() + line.length() > TRACE_MAX) {
                    text.append("[... the rest left out ...]\n");
                    break;
                }
                text.append(line).append('\n');
                lines++;
            }
        }
        return text.toString();
    }

    private static byte[] readAll(InputStream in, int max) throws IOException {
        if (in == null) return null;
        try (InputStream from = in) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] chunk = new byte[1 << 16];
            for (int n; (n = from.read(chunk)) > 0; ) {
                if (bytes.size() + n > max) throw new IOException("a trace of more than " + max + " bytes");
                bytes.write(chunk, 0, n);
            }
            return bytes.toByteArray();
        }
    }

    // ---- the log --------------------------------------------------------------------------------

    /** Where the loader's files of a process may be, in the order they are looked at: the external
     *  files folder's logs/, that folder itself (an older version's, until a start moves them), then
     *  the internal files folder's the same; in each, the newest run's first. */
    private static List<File> logFiles(Context context, String processName) {
        List<File> files = new ArrayList<>();
        for (File folder : new File[] {context.getExternalFilesDir(null), context.getFilesDir()}) {
            if (folder == null) continue; // no external one now
            for (File place : new File[] {new File(folder, LOGS), folder}) {
                for (String run : RUNS) files.add(new File(place, logName(processName, run)));
            }
        }
        return files;
    }

    /** The loader's file of a process for one of RUNS: "last-run.log", and for a process other
     *  than the main one, its name's part after ':' too ("last-run-netplay.log"; xgloader.c
     *  processSuffix keeps the same characters). */
    private static String logName(String processName, String run) {
        StringBuilder suffix = new StringBuilder();
        int colon = processName != null ? processName.indexOf(':') : -1;
        if (colon >= 0) {
            for (char c : processName.substring(colon + 1).toCharArray()) {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.') {
                    if (suffix.length() < 39) suffix.append(c);
                }
            }
        }
        return run + (suffix.length() > 0 ? "-" + suffix : "") + ".log";
    }

    private static void log(Context context, ApplicationExitInfo exit, StringBuilder out) throws IOException {
        for (File file : logFiles(context, exit.getProcessName())) {
            if (file.isFile() && logOf(file) == exit.getPid()) {
                logLines(file, "The game's log of that run", out);
                return;
            }
        }
        out.append("No log of that run (process ").append(exit.getPid()).append(") is left.\n");
    }

    /** The pid a log's first line names, or -1. */
    private static int logOf(File file) throws IOException {
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(file), StandardCharsets.UTF_8))) {
            String first = r.readLine();
            Matcher m = first != null ? LOG_FIRST_LINE.matcher(first) : null;
            return m != null && m.find() ? Integer.parseInt(m.group(1)) : -1;
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    /** Its first LOG_HEAD lines and its last LOG_TAIL (all of it when that is about as long). */
    private static void logLines(File file, String what, StringBuilder out) throws IOException {
        List<String> head = new ArrayList<>();
        ArrayDeque<String> tail = new ArrayDeque<>();
        int count = 0;
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(file), StandardCharsets.UTF_8))) {
            for (String line; (line = r.readLine()) != null; count++) {
                line = cut(line, LINE_MAX);
                if (head.size() < LOG_HEAD) {
                    head.add(line);
                    continue;
                }
                tail.addLast(line);
                if (tail.size() > LOG_TAIL + 10) tail.removeFirst();
            }
        }
        out.append(what).append(" (").append(file.getName()).append(", ").append(count).append(" lines):\n");
        for (String line : head) out.append(line).append('\n');
        int dropped = count - head.size() - tail.size(); // let go while reading
        if (dropped > 0 || tail.size() > LOG_TAIL + 5) {
            while (tail.size() > LOG_TAIL) tail.removeFirst();
            out.append("[... ").append(count - head.size() - tail.size()).append(" lines left out ...]\n");
        }
        for (String line : tail) out.append(line).append('\n');
    }
}
