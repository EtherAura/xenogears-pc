// The crash report (xg-wm72t, GitHub xenogears-pc #16): players have no logcat, and a crash at the
// start left them nothing to send. At each start XgActivity asks Android how the app's processes
// ended (ApplicationExitInfo, which the system keeps across starts) and, for a crash or an ANR it
// has not offered yet, shows this report before SDL and the game start (CrashReportActivity). It
// holds the app and the device, the exit, the crash and the game's log of that run. Nothing is
// sent anywhere: the player copies or shares it.
//
// Which exits: the newest native crash, Java crash or ANR of any of the app's processes, newer
// than the last one offered (OFFERED, so each is offered once) and than this version's install (a
// crash of an earlier version has another version's log, or none). The report's own process
// (":report") is left out: a report that crashed would be offered again at every start.
//
// The crash: a native crash's tombstone (Tombstone); a Java crash's exception, which Android does
// not keep (its trace is empty), so keepJavaCrashes writes it to JAVA_CRASH; an ANR's trace, its
// start. The log: the loader writes the game's stderr to last-run.log, moving the run before's to
// previous-run.log first (port/android/loader/xgloader.c), in the external files folder (the
// internal one when there is none). XgActivity shows the report before the loader runs at that
// start, so the crashed run's log is still last-run.log then; the file whose first line names the
// exit's pid is the one shown, wherever it is, and none when neither does.
package io.github.etheraura.xgport;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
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

    private CrashReport() {
    }

    // ---- which exit -----------------------------------------------------------------------------

    static boolean reported(int reason) {
        return reason == ApplicationExitInfo.REASON_CRASH_NATIVE || reason == ApplicationExitInfo.REASON_CRASH
               || reason == ApplicationExitInfo.REASON_ANR;
    }

    /** The app's processes (any of them) whose exits the system keeps as crashes or ANRs, as decimal
     *  numbers separated by commas, "none" for not one; null when the system says nothing. The game's
     *  GPU setup reads it (XG_ANDROID_CRASHED, port/src/gpu/vk_safestart.c): a start that died in its
     *  setup leaves a marker naming its process, and only a marker of one of these makes the next
     *  start a safe start; another process's was ended (swept away, stopped by the system). */
    static String crashedProcesses(Context context) {
        ActivityManager am = context.getSystemService(ActivityManager.class);
        if (am == null) return null;
        StringBuilder pids = new StringBuilder();
        for (ApplicationExitInfo exit : am.getHistoricalProcessExitReasons(context.getPackageName(), 0, EXITS)) {
            if (!reported(exit.getReason())) continue;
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
            if (!reported(exit.getReason()) || exit.getTimestamp() <= since || own.equals(exit.getProcessName())) continue;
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
        out.append("Device: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL);
        if (!Build.SOC_MODEL.isEmpty() && !Build.UNKNOWN.equals(Build.SOC_MODEL)) {
            out.append(", chip ").append(Build.SOC_MANUFACTURER).append(' ').append(Build.SOC_MODEL);
        }
        out.append('\n');
        out.append("Android: ").append(Build.VERSION.RELEASE).append(" (SDK ").append(sdk()).append("), security patch ")
           .append(Build.VERSION.SECURITY_PATCH).append(", build ").append(Build.ID).append('\n');
        out.append("Exit: ").append(reason(exit.getReason())).append(", ").append(utc(exit.getTimestamp()))
           .append(", process ").append(exit.getProcessName()).append(" (pid ").append(exit.getPid()).append(")\n");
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
            } else {
                anr(exit, out);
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

    private static String reason(int reason) {
        switch (reason) {
        case ApplicationExitInfo.REASON_CRASH_NATIVE: return "native crash";
        case ApplicationExitInfo.REASON_CRASH: return "Java crash";
        case ApplicationExitInfo.REASON_ANR: return "not responding (ANR)";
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
            out.append("No tombstone: Android kept no trace of this crash.\n");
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

    /** The loader's file of a process: "last-run.log", "previous-run.log", and for a process other
     *  than the main one, its name's part after ':' too ("last-run-netplay.log"; xgloader.c
     *  processSuffix keeps the same characters). */
    static String logName(String processName, boolean previous) {
        StringBuilder suffix = new StringBuilder();
        int colon = processName != null ? processName.indexOf(':') : -1;
        if (colon >= 0) {
            for (char c : processName.substring(colon + 1).toCharArray()) {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.') {
                    if (suffix.length() < 39) suffix.append(c);
                }
            }
        }
        return (previous ? "previous-run" : "last-run") + (suffix.length() > 0 ? "-" + suffix : "") + ".log";
    }

    private static void log(Context context, ApplicationExitInfo exit, StringBuilder out) throws IOException {
        List<File> folders = new ArrayList<>();
        File external = context.getExternalFilesDir(null);
        if (external != null) folders.add(external);
        folders.add(context.getFilesDir());
        for (File folder : folders) {
            for (boolean previous : new boolean[] {false, true}) {
                File file = new File(folder, logName(exit.getProcessName(), previous));
                if (file.isFile() && logOf(file) == exit.getPid()) {
                    logLines(file, out);
                    return;
                }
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
    private static void logLines(File file, StringBuilder out) throws IOException {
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
        out.append("The game's log of that run (").append(file.getName()).append(", ").append(count).append(" lines):\n");
        for (String line : head) out.append(line).append('\n');
        int dropped = count - head.size() - tail.size(); // let go while reading
        if (dropped > 0 || tail.size() > LOG_TAIL + 5) {
            while (tail.size() > LOG_TAIL) tail.removeFirst();
            out.append("[... ").append(count - head.size() - tail.size()).append(" lines left out ...]\n");
        }
        for (String line : tail) out.append(line).append('\n');
    }
}
