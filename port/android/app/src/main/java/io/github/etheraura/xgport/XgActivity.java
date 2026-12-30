// The app's activity (xg-mrj.3.6): SDL's, loading libxgloader.so
// (port/android/loader/xgloader.c), which loads the region's game library.
//
// Discs (xg-mrj.3.7) are read where they are, through the Storage Access
// Framework: the player picks the folder that holds the images once (the
// system's folder picker), the grant is kept across launches
// (takePersistableUriPermission), and every launch opens the images in it
// (and one folder down: a folder per disc, as Redump sets come) and passes
// their file descriptors to the loader, which sorts them by region and disc.
// Nothing is copied.
//
// The BIOS image (its font draws the save titles' chapter names and the text
// over some scenes: port/src/system/krom.c) is a file the player chose in the
// menu (the system's file picker, its grant kept too), else none when so
// chosen, else the first 512 KB .bin in the disc folder. With none, the game
// asks for one at the start ("--bios-ask") until told to go on without
// (port/src/system/android.c androidBiosAsk). A choice made while the game
// runs is opened here and taken by the game (takeBios).
//
// The other disc, when the folder lacks it (xg-ve5y), is a file the player
// chooses when the game asks for it (or in the menu): opened here and taken
// by the game (takeDisc), which reads what is on it; once the game has it as
// the other disc it is kept (keepDisc, the grant too) and passed with the
// folder's images at every start.
//
// Packs (texture-packs/, ui-packs/... : port/src/system/engine.c) are read
// from the app's own folder (Android/data/<package>/files). The player
// copies one in from a folder picked in the menu (Packs > Copy in a pack:
// PackCopy), or over USB from a computer.
//
// A picture of the game that the player saves goes into the phone's gallery:
// the game writes it into the cache folder, then calls savePicture and
// takePictureResult (PictureSave).
//
// The game's menu calls chooseDiscFolder, discFolder, copyPack, packCopyStatus,
// cancelPackCopy, chooseBiosFile, useFolderBios, useNoBios, biosAskOff,
// takeBios, biosName, chooseDiscImage, takeDisc, keepDisc and reportProblem
// (port/src/system/android.c); a new disc folder applies at
// the next start. The update check (a build with the updater: port/src/update)
// fetches with http. The game itself starts before the picker returns (SDL starts
// it as soon as the surface first comes up), so when a folder arrives while the
// game runs without a disc (the first start) the app starts again with it.
//
// The picture (xg-mrj.3.9): the game shows 60 pictures a second (the PS1's
// NTSC field rate, paced by the port), so the surface asks the system for 60
// Hz (Surface.setFrameRate, a fixed-rate source): a 90 or 120 Hz screen then
// runs at 60, or at 120 showing each picture twice, instead of pacing 60
// pictures into 90.
//
// After a crash or an ANR (xg-wm72t), or a start that failed or was killed on the screen
// (xg-kj77p), the next start shows a report first, before SDL: the device, the crash and the end
// of the game's log, for the player to copy or share (CrashReport, CrashReportActivity, onCreate).
// The launcher icon's Report a problem (published at each start: CrashReport.publishShortcut)
// shows the report itself, crash or none, without this activity; the menu's does through it
// (reportProblem).
//
// SDL's message boxes, the game's and the loader's, show in the game's look (MenuLook), not as
// Android's dialogs (messageboxCreateAndShow, xg-yop1v).
//
// A test's options, in every build: the lines KEY=VALUE (XG_* options) of xenogears.env in the
// app's own folder, which no other app can write (port/android/loader/xgloader.c):
//   adb push xenogears.env /sdcard/Android/data/io.github.etheraura.xgport/files/
//
// The activity is exported (the launcher starts it), so any installed app can start it with
// extras. It takes one from anyone: --es region us|jp. The development extras below, which hand
// it options, paths to read and copy from, and timings, are taken in a debuggable build only
// (testBuild; tools/build_android.sh builds one by default), and a release build logs each one
// it ignores:
//   adb shell am start -n io.github.etheraura.xgport/.XgActivity \
//       --es region jp --es env "XG_FIELD=13;XG_BIOS=none"
//   --es env "KEY=VALUE;..." options as xenogears.env's lines (the loader takes XG_* ones only)
//   --ez discs-picker true   asks for the disc folder again
//   --es discs-dir PATH      images from a folder the app can read directly (its own
//                            storage: tests), passed the same way, without the picker
//   --es disc-pick PATH      the file chooseDiscImage gives, one the app reads directly
//                            (its own storage: tests), without the picker
//   --es pack-dir PATH --es pack-kind texture
//                            copies a pack in from a folder the app reads directly (its
//                            own storage: tests), as Packs > Copy in a pack does from a
//                            picked one
//   --ei test-background MS  goes to the background MS milliseconds after the start
//                            (moveTaskToBack: the surface is destroyed; "am start" of this
//                            activity brings it back), for the lifecycle tests
package io.github.etheraura.xgport;

import android.app.Dialog;
import android.app.UiModeManager;
import android.content.ClipData;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.UriPermission;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.res.Configuration;
import android.database.Cursor;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.Display;
import android.view.Gravity;
import android.view.WindowManager;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.accessibility.AccessibilityManager;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.Locale;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.atomic.AtomicReference;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

public class XgActivity extends SDLActivity {
    private static final String TAG = "xenogears";
    private static final int PICK_DISC_FOLDER = 0x5847;
    private static final int PICK_PACK = 0x5848;
    private static final int PICK_BIOS = 0x5849;
    private static final int PICK_DISC = 0x584A;
    private static final int SAVE_STATE_AS = 0x584B;
    private static final int IMPORT_STATE = 0x584C;
    private static final long STATE_IMPORT_MAX_BYTES = 64L * 1024L * 1024L; /* 64 MiB hard cap */
    private static final String PREFS = "xgport";
    private static final String DISC_DOC = "discDoc"; // the other disc chosen in the game: its URI (or a test's path)
    private static final String DISC_NAME = "discName";
    private static final String DISC_TREE = "discTree";
    private static final String BIOS_DOC = "biosDoc"; // the chosen file's URI, or BIOS_NONE
    private static final String BIOS_NAME = "biosName";
    private static final String BIOS_ASK_OFF = "biosAskOff"; // "go on without" at the start's question
    private static final String BIOS_NONE = "none";
    private static final long BIOS_SIZE = 524288L;
    private PackCopy packCopy;
    private PictureSave pictureSave;
    // The BIOS image as the player knows it ("" for none), and the game's answer to take
    // (takeBios): "ok|FD|NAME", "error|notbios|NAME", "error|open|NAME", "error|nofolder|FOLDER",
    // "error|nopicker|", "cancel|", or "" while nothing is owed.
    private static volatile String biosShown = "";
    private final AtomicReference<String> biosAnswer = new AtomicReference<>("");
    // The other disc's answer to take (takeDisc): "ok|FD|NAME", "error|open|NAME", "error|nopicker|",
    // "cancel|", or "" while nothing is owed; and the file given, until the game keeps it (keepDisc).
    private final AtomicReference<String> discAnswer = new AtomicReference<>("");
    private volatile String discGiven, discGivenName;
    private final AtomicReference<String> stateImportAnswer = new AtomicReference<>("");
    private volatile File pendingSaveAsFile;
    private String packKind = "texture";
    // The game started with no disc image from the chosen folder (getArguments, on SDL's thread).
    private volatile boolean startedWithoutDisc;
    private final AtomicReference<String> engineStart = new AtomicReference<>();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Claim it before the crash report or SDL can end this process without ever calling getArguments.
        if (offersCrashReport()) engineStart.set(EngineStart.take(prefs(), getIntent(), savedInstanceState != null));
        // After a crash (xg-wm72t): its report first, before SDL and the game, in an activity of
        // its own (CrashReportActivity), since a crash at the start would take a dialog over the
        // game with it. This process then ends here, before SDLActivity.onCreate: SDL makes its
        // activity once per process (made again, it ends the process: "activity finished"), and the
        // report's Start the game starts this activity anew, in a new process. No report owed: the
        // start goes on as before.
        Log.i(TAG, "Android build " + Build.ID);
        CrashReport.keepJavaCrashes(this);
        CrashReport.publishShortcut(this); // before anything that can fail (the native game)
        if (offersCrashReport() && CrashReportActivity.offer(this)) {
            finish();
            System.exit(0);
        }
        super.onCreate(savedInstanceState);
        cleanStateShareCaches();
        PictureSave.clean(getCacheDir(), System.currentTimeMillis());
        readDevExtras();
        requestGameRefreshRate();
        readUpdateAllowed();
        if (devDiscsPicker || (discTree() == null && devDiscsDir == null)) {
            pickDiscFolder();
        }
        if (devPackDir != null) {
            packCopy().startFromFolder(new File(devPackDir), devPackKind != null ? devPackKind : "texture");
        }
        int away = devBackground;
        if (away > 0) {
            new Handler(Looper.getMainLooper()).postDelayed(() -> {
                Log.i(TAG, "test: to the background");
                moveTaskToBack(true);
            }, away);
        }
    }

    /** Whether this activity's start shows a crash report that is owed (XgNetplayActivity's does
     *  not: it starts from the running game). */
    boolean offersCrashReport() {
        return true;
    }

    private DisplayManager displayManager;
    private final DisplayManager.DisplayListener displayListener = new DisplayManager.DisplayListener() {
        @Override
        public void onDisplayAdded(int displayId) {}

        @Override
        public void onDisplayRemoved(int displayId) {}

        @Override
        public void onDisplayChanged(int displayId) {
            Display display = getDisplay();
            if (display != null && display.getDisplayId() == displayId) {
                requestGameRefreshRate();
            }
        }
    };

    @Override
    protected void onStart() {
        super.onStart();
        displayManager = getSystemService(DisplayManager.class);
        if (displayManager != null) {
            displayManager.registerDisplayListener(displayListener, new Handler(Looper.getMainLooper()));
        }
        requestGameRefreshRate(); // The game may have moved while the listener was stopped.
    }

    @Override
    protected void onStop() {
        if (displayManager != null) {
            displayManager.unregisterDisplayListener(displayListener);
            displayManager = null;
        }
        super.onStop();
    }

    @Override
    public void onConfigurationChanged(Configuration changed) {
        super.onConfigurationChanged(changed);
        requestGameRefreshRate();
    }

    /* Mode ids belong to one display. Keep its resolution and clear an old request if none fits. */
    private void requestGameRefreshRate() {
        Display display = getDisplay();
        int id = 0;
        if (display != null) {
            Display.Mode current = display.getMode();
            Display.Mode[] modes = display.getSupportedModes();
            int[] ids = new int[modes.length];
            int[] widths = new int[modes.length];
            int[] heights = new int[modes.length];
            float[] rates = new float[modes.length];
            for (int i = 0; i < modes.length; i++) {
                ids[i] = modes[i].getModeId();
                widths[i] = modes[i].getPhysicalWidth();
                heights[i] = modes[i].getPhysicalHeight();
                rates[i] = modes[i].getRefreshRate();
            }
            id = RefreshMode.pick(current.getPhysicalWidth(), current.getPhysicalHeight(),
                                  ids, widths, heights, rates);
        }
        WindowManager.LayoutParams params = getWindow().getAttributes();
        // Setting the mode can itself trigger onDisplayChanged.
        if (params.preferredDisplayModeId != id) {
            params.preferredDisplayModeId = id;
            getWindow().setAttributes(params);
            Log.i(TAG, "requested game display mode " + id);
        }
    }

    // ---- the surface ------------------------------------------------------------------

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new GameSurface(context);
    }

    // The display cutouts (xg-mrj.3.13), "W,H;l,t,r,b;..." in the surface's pixels: the touch pad
    // keeps its controls off them (port/src/system/touch.c). Kept here when the window's insets
    // arrive, on the UI thread, before SDL learns of the change; the game reads the text
    // (cutoutRects), never these objects.
    static volatile String cutouts = "";

    public String cutoutRects() {
        return cutouts;
    }

    /** SDL's surface, asking for the game's 60 Hz whenever it is (re)made. */
    static class GameSurface extends SDLSurface {
        GameSurface(Context context) {
            super(context);
        }

        @Override
        public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
            StringBuilder text = new StringBuilder();
            text.append(v.getWidth()).append(',').append(v.getHeight());
            DisplayCutout cut = insets.getDisplayCutout();
            if (cut != null) {
                for (Rect r : cut.getBoundingRects()) {
                    text.append(';').append(r.left).append(',').append(r.top).append(',').append(r.right).append(',').append(r.bottom);
                }
            }
            cutouts = text.toString();
            return super.onApplyWindowInsets(v, insets);
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            // SDL reads the size and rate from the display it saved when the view was made.
            Display display = getDisplay();
            if (display != null) mDisplay = display;
            super.surfaceChanged(holder, format, width, height);
            Surface surface = holder.getSurface();
            if (surface != null && surface.isValid()) {
                try {
                    if (Build.VERSION.SDK_INT >= 31) {
                        surface.setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE,
                                             Surface.CHANGE_FRAME_RATE_ALWAYS);
                    } else {
                        // Android 11 has no change strategy: the rate changes only where the
                        // switch is seamless (Surface.setFrameRate's two-argument form).
                        surface.setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                    }
                    Log.i(TAG, "surface " + width + "x" + height + ": 60 Hz asked for");
                } catch (Exception e) {
                    Log.w(TAG, "surface: no frame rate: " + e);
                }
            }
        }
    }

    // The game is landscape only (AndroidManifest.xml: sensorLandscape, either way up by the
    // sensor). SDL sets the orientation again when it makes its window, and for a resizable
    // window with no SDL_HINT_ORIENTATIONS it asks for any orientation the user's rotation
    // setting allows (FULL_USER): turned upright, the game went to portrait and its surface was
    // made again (xg-098). The manifest's choice is kept instead, on the UI thread.
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        runOnUiThread(() -> {
            setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
            Log.i(TAG, "orientation: landscape kept (SDL asked for a " + w + "x" + h
                       + (resizable ? " resizable" : "") + " window, hint '" + hint + "')");
        });
    }

    // SDL's message boxes (SDL_ShowMessageBox, which calls SDLActivity.messageboxShowMessageBox): the
    // game's own, a GPU it cannot run among them (port/src/main.c explainGpuFailure), and the loader's
    // (a game library that did not load: port/android/loader/xgloader.c), in the game's look (MenuLook)
    // instead of Android's dialog, which neither can draw with the game's renderer. The text comes in
    // the language the game gave it. SDL's thread waits on messageboxSelection until the dialog goes,
    // then returns the id of the button taken (-1 for none). The return key's button is the one the
    // pointer starts at, the escape key's the one Back takes; SDL's colours and kind (error, warning,
    // information) are not shown, as the game's messages show neither.
    @Override
    protected void messageboxCreateAndShow(Bundle args) {
        int[] flags = args.getIntArray("buttonFlags");
        int[] ids = args.getIntArray("buttonIds");
        String[] texts = args.getStringArray("buttonTexts");
        int count = texts == null || ids == null || flags == null ? 0
                    : Math.min(texts.length, Math.min(ids.length, flags.length));
        String[] choices = new String[count];
        int chosen = 0;
        int back = MenuLook.BACK_NONE;
        for (int i = 0; i < count; i++) {
            choices[i] = texts[i];
            if ((flags[i] & 0x1) != 0) chosen = i; // SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT
            if ((flags[i] & 0x2) != 0) back = i;   // SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT
        }
        Dialog box = MenuLook.message(this, null, args.getString("message"), choices, chosen, back, taken -> {
            if (taken >= 0) messageboxSelection[0] = ids[taken];
        });
        box.setTitle(args.getString("title")); // what accessibility services read for the window
        box.setOnDismissListener(gone -> {
            synchronized (messageboxSelection) {
                messageboxSelection.notify();
            }
        });
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "xgloader"};
    }

    @Override
    protected String[] getArguments() {
        ArrayList<String> args = new ArrayList<>();
        String region = getIntent().getStringExtra("region");
        String tag = region != null ? region.toLowerCase(Locale.ROOT) : null;
        if ("us".equals(tag) || "jp".equals(tag)) {
            args.add("--region");
            args.add(tag);
        } else if (region != null) {
            Log.w(TAG, "region: " + region + " ignored (us or jp)");
        }
        if (devEnv != null) {
            args.add("--env");
            args.add(devEnv);
        }
        String start = engineStart.getAndSet(null);
        if (start != null) {
            args.add("--extra-start");
            args.add(start);
        }
        try {
            String version = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
            if (version != null) {
                args.add("--app-version"); // save states record it (port/src/system/statefile.c)
                args.add(version);
            }
        } catch (Exception e) {
            Log.w(TAG, "no version: " + e);
        }
        try {
            String crashed = CrashReport.crashedProcesses(this);
            if (crashed != null) {
                args.add("--crashed"); // the safe start's (port/src/gpu/vk_safestart.c)
                args.add(crashed);
            }
        } catch (Exception e) {
            Log.w(TAG, "no exit reasons: " + e);
        }
        String dir = devDiscsDir;
        Uri tree = discTree();
        FoundBios found = new FoundBios();
        if (dir != null) {
            scanFiles(new File(dir), "", 0, args, found);
        } else if (tree != null) {
            scan(getContentResolver(), tree, DocumentsContract.getTreeDocumentId(tree), "", 0, args, found);
        }
        startedWithoutDisc = dir == null && !args.contains("--image");
        if (args.contains("--image")) {
            chosenDiscArgument(args);
        }
        biosArguments(args, found, dir == null && tree != null);
        return args.toArray(new String[0]);
    }

    /** A disc image's name (lower case): a raw .bin, .iso or .img, or a .chd or PSP .pbp, which the loader
     *  reads through port/src/cd/container.c (a .pbp may hold both discs). */
    private static boolean isImageName(String lower) {
        return lower.endsWith(".bin") || lower.endsWith(".iso") || lower.endsWith(".img") || lower.endsWith(".chd")
               || lower.endsWith(".pbp");
    }

    // ---- the BIOS image ---------------------------------------------------------------

    /** The first BIOS image (a 512 KB .bin) a scan found, opened only when it is the one used. */
    private static final class FoundBios {
        Uri doc;     // in the chosen folder
        File file;   // in a folder the app reads directly (discs-dir)
        String name; // its path in the folder
    }

    /** The BIOS image the game starts with: the file chosen in the menu, else none when so
     *  chosen, else the disc folder's. With none, "--bios-ask" (the player's own folder only, not a
     *  development start's discs-dir) until the player has said to go on without. */
    private void biosArguments(ArrayList<String> args, FoundBios found, boolean playerFolder) {
        boolean none = BIOS_NONE.equals(prefs().getString(BIOS_DOC, null));
        Uri chosen = chosenBios();
        int fd = -1;
        String name = null;
        if (chosen != null) {
            fd = openDoc(chosen);
            name = prefs().getString(BIOS_NAME, "BIOS");
            if (fd < 0) Log.w(TAG, "bios: the chosen file cannot be opened; the disc folder's instead");
        }
        if (fd < 0 && !none && found.name != null) {
            fd = openFound(found);
            name = found.name;
        }
        if (fd >= 0) {
            args.add("--bios");
            args.add(fd + ":" + name);
            biosShown = name;
        } else {
            biosShown = "";
            if (playerFolder && !none && args.contains("--image") && !prefs().getBoolean(BIOS_ASK_OFF, false)) {
                args.add("--bios-ask");
            }
        }
    }

    /** The BIOS file chosen in the menu, while its grant is still held. */
    private Uri chosenBios() {
        String saved = prefs().getString(BIOS_DOC, null);
        if (saved == null || saved.equals(BIOS_NONE)) {
            return null;
        }
        Uri doc = Uri.parse(saved);
        return granted(doc) ? doc : null;
    }

    /** A file's read grant is still held (kept with takePersistableUriPermission). */
    private boolean granted(Uri doc) {
        for (UriPermission p : getContentResolver().getPersistedUriPermissions()) {
            if (p.getUri().equals(doc) && p.isReadPermission()) {
                return true;
            }
        }
        return false;
    }

    private int openDoc(Uri doc) {
        try {
            ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(doc, "r");
            return pfd != null ? pfd.detachFd() : -1;
        } catch (Exception e) {
            Log.w(TAG, "open: " + doc + ": " + e);
            return -1;
        }
    }

    private static int openFile(File f) {
        try {
            return ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY).detachFd();
        } catch (Exception e) {
            Log.w(TAG, "open: " + f + ": " + e);
            return -1;
        }
    }

    private int openFound(FoundBios found) {
        if (found.doc != null) {
            return openDoc(found.doc);
        }
        try {
            return ParcelFileDescriptor.open(found.file, ParcelFileDescriptor.MODE_READ_ONLY).detachFd();
        } catch (Exception e) {
            Log.w(TAG, "bios: " + found.file + ": " + e);
            return -1;
        }
    }

    /** The chosen file's grant given back (another file or none chosen instead). */
    private void forgetChosenBios() {
        Uri before = chosenBios();
        if (before != null) {
            try {
                getContentResolver().releasePersistableUriPermission(before, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (SecurityException e) {
                Log.w(TAG, "bios: " + e);
            }
        }
        prefs().edit().remove(BIOS_DOC).remove(BIOS_NAME).commit();
    }

    /** An answer for the game; one it did not take is dropped (its descriptor closed). */
    private void answerBios(String text) {
        String old = biosAnswer.getAndSet(text);
        if (old.startsWith("ok|")) {
            try {
                ParcelFileDescriptor.adoptFd(Integer.parseInt(old.split("\\|", 3)[1])).close();
            } catch (Exception e) {
                Log.w(TAG, "bios: " + e);
            }
        }
    }

    private void pickBios() {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        pick.setType("*/*");
        pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        Uri tree = discTree(); // the picker opens in the disc folder
        if (tree != null) {
            pick.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
                          DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)));
        }
        try {
            startActivityForResult(pick, PICK_BIOS);
        } catch (Exception e) {
            Log.w(TAG, "no file picker: " + e);
            answerBios("error|nopicker|");
        }
    }

    /** The picker's file: a 512 KB one is kept (its grant too), opened and handed to the game. */
    private void biosPicked(Uri doc) {
        if (doc == null) {
            answerBios("cancel|");
            return;
        }
        String name = "BIOS";
        long size = -1;
        String[] columns = {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        try (Cursor c = getContentResolver().query(doc, columns, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                if (!c.isNull(0)) name = c.getString(0);
                if (!c.isNull(1)) size = c.getLong(1);
            }
        } catch (Exception e) {
            Log.w(TAG, "bios: " + e);
        }
        if (size != BIOS_SIZE) {
            answerBios("error|notbios|" + name);
            return;
        }
        Uri before = chosenBios();
        if (before == null || !before.equals(doc)) {
            forgetChosenBios();
        }
        try {
            getContentResolver().takePersistableUriPermission(doc, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "bios: the grant cannot be kept: " + e);
        }
        prefs().edit().putString(BIOS_DOC, doc.toString()).putString(BIOS_NAME, name).commit();
        int fd = openDoc(doc);
        if (fd < 0) {
            answerBios("error|open|" + name);
            return;
        }
        Log.i(TAG, "bios: " + name + " chosen");
        biosShown = name;
        answerBios("ok|" + fd + "|" + name);
    }

    // ---- the other disc -----------------------------------------------------------

    /** The other disc chosen in the game, after the folder's images: the loader keeps the first
     *  image of each disc, so one put in the folder since wins. */
    private void chosenDiscArgument(ArrayList<String> args) {
        String saved = prefs().getString(DISC_DOC, null);
        if (saved == null) {
            return;
        }
        int fd = -1;
        if (saved.startsWith("/")) {
            if (testBuild()) fd = openFile(new File(saved)); // a test's (disc-pick)
        } else if (granted(Uri.parse(saved))) {
            fd = openDoc(Uri.parse(saved));
        }
        if (fd < 0) {
            Log.w(TAG, "discs: the chosen other disc cannot be opened (" + prefs().getString(DISC_NAME, saved) + ")");
            return;
        }
        args.add("--image");
        args.add(fd + ":" + prefs().getString(DISC_NAME, "disc"));
    }

    /** An answer for the game; one it did not take is dropped (its descriptor closed). */
    private void answerDisc(String text) {
        String old = discAnswer.getAndSet(text);
        if (old.startsWith("ok|")) {
            try {
                ParcelFileDescriptor.adoptFd(Integer.parseInt(old.split("\\|", 3)[1])).close();
            } catch (Exception e) {
                Log.w(TAG, "discs: " + e);
            }
        }
    }

    private void pickDisc() {
        String test = devDiscPick;
        if (test != null) {
            File f = new File(test);
            discGiven(test, f.getName(), openFile(f));
            return;
        }
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        pick.addCategory(Intent.CATEGORY_OPENABLE);
        pick.setType("*/*");
        pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        Uri tree = discTree(); // the picker opens in the disc folder
        if (tree != null) {
            pick.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
                          DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)));
        }
        try {
            startActivityForResult(pick, PICK_DISC);
        } catch (Exception e) {
            Log.w(TAG, "no file picker: " + e);
            answerDisc("error|nopicker|");
        }
    }

    /** The picker's file, opened and handed to the game, which reads what is on it. */
    private void discPicked(Uri doc) {
        if (doc == null) {
            answerDisc("cancel|");
            return;
        }
        String name = "disc";
        String[] columns = {OpenableColumns.DISPLAY_NAME};
        try (Cursor c = getContentResolver().query(doc, columns, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) name = c.getString(0);
        } catch (Exception e) {
            Log.w(TAG, "discs: " + e);
        }
        discGiven(doc.toString(), name, openDoc(doc));
    }

    private void discGiven(String doc, String name, int fd) {
        if (fd < 0) {
            answerDisc("error|open|" + name);
            return;
        }
        discGiven = doc;
        discGivenName = name;
        Log.i(TAG, "discs: " + name + " given to the game");
        answerDisc("ok|" + fd + "|" + name);
    }

    // ---- the disc folder ----------------------------------------------------------

    private void pickDiscFolder() {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        try {
            startActivityForResult(pick, PICK_DISC_FOLDER);
        } catch (Exception e) {
            Log.w(TAG, "no folder picker: " + e);
        }
    }

    private void pickPack() {
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            startActivityForResult(pick, PICK_PACK);
        } catch (Exception e) {
            Log.w(TAG, "no folder picker: " + e);
        }
    }

    private synchronized PackCopy packCopy() {
        if (packCopy == null) {
            packCopy = new PackCopy(this, getExternalFilesDir(null));
        }
        return packCopy;
    }

    // ---- the game's pictures (port/src/system/picturefile.c, android.c) ----------------

    private synchronized PictureSave pictureSave() {
        if (pictureSave == null) {
            pictureSave = new PictureSave(getContentResolver(), getCacheDir());
        }
        return pictureSave;
    }

    /** A PNG file of the game's in the cache folder into the gallery (answered by takePictureResult). */
    public void savePicture(String path) {
        pictureSave().save(path);
    }

    /** The answers to savePicture in their order, each once ("" while there is none). */
    public String takePictureResult() {
        return pictureSave().take();
    }

    // ---- the game's menu (port/src/system/android.c) ---------------------------------

    // A readable file from getArguments can still fail the game's full disc check.
    public void noDiscAtStart() {
        if (devDiscsDir == null) startedWithoutDisc = true;
    }

    public void chooseDiscFolder() {
        runOnUiThread(this::pickDiscFolder);
    }

    /** Copy a pack in: kind texture, ui, portrait, sprite or glyph (its library). */
    public void copyPack(String kind) {
        if (packCopy().busy()) {
            return;
        }
        packKind = kind;
        runOnUiThread(this::pickPack);
    }

    /** The copy's progress (PackCopy.status). */
    public String packCopyStatus() {
        return packCopy().status();
    }

    public void cancelPackCopy() {
        packCopy().requestCancel();
    }

    /** A BIOS file from the system's picker (answered by takeBios). */
    public void chooseBiosFile() {
        runOnUiThread(this::pickBios);
    }

    /** The disc folder's BIOS image instead of a chosen file (answered by takeBios). */
    public void useFolderBios() {
        runOnUiThread(() -> {
            forgetChosenBios();
            FoundBios found = new FoundBios();
            String dir = devDiscsDir;
            Uri tree = discTree();
            if (dir != null) {
                scanFiles(new File(dir), "", 0, null, found);
            } else if (tree != null) {
                scan(getContentResolver(), tree, DocumentsContract.getTreeDocumentId(tree), "", 0, null, found);
            }
            int fd = found.name != null ? openFound(found) : -1;
            biosShown = fd >= 0 ? found.name : "";
            answerBios(fd >= 0 ? "ok|" + fd + "|" + found.name : "error|nofolder|" + discFolder());
        });
    }

    /** No BIOS image, not even the disc folder's (the game blanks its glyphs itself). */
    public void useNoBios() {
        runOnUiThread(() -> {
            forgetChosenBios();
            prefs().edit().putString(BIOS_DOC, BIOS_NONE).commit();
            biosShown = "";
        });
    }

    /** The start's question answered "go on without": not asked again. */
    public void biosAskOff() {
        runOnUiThread(() -> prefs().edit().putBoolean(BIOS_ASK_OFF, true).commit());
    }

    /** The answer to chooseBiosFile or useFolderBios, once ("" while there is none). */
    public String takeBios() {
        return biosAnswer.getAndSet("");
    }

    /** The BIOS image the game has as the player knows it ("" for none). */
    public String biosName() {
        return biosShown;
    }

    /** A debuggable build (a test's): only there are the development extras taken (the header),
     *  options and paths any app could pass in the intent. */
    private boolean testBuild() {
        return (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
    }

    // The development extras (the header), read once in onCreate, on the UI thread: the game's
    // thread reads them too (discFolder), where no Log or Binder call may be made (restartApp).
    // None is taken in a release build.
    private static final String[] DEV_EXTRAS = {"env", "discs-picker", "discs-dir", "disc-pick", "pack-dir",
                                                "pack-kind", "test-background"};
    private String devEnv, devDiscsDir, devDiscPick, devPackDir, devPackKind;
    private boolean devDiscsPicker;
    private int devBackground;

    private void readDevExtras() {
        Intent in = getIntent();
        if (!testBuild()) {
            for (String name : DEV_EXTRAS) {
                if (in.hasExtra(name)) {
                    Log.w(TAG, "the extra " + name + " is ignored: a debuggable build's only (options: xenogears.env)");
                }
            }
            return;
        }
        devEnv = in.getStringExtra("env");
        devDiscsPicker = in.getBooleanExtra("discs-picker", false);
        devDiscsDir = in.getStringExtra("discs-dir");
        devDiscPick = in.getStringExtra("disc-pick");
        devPackDir = in.getStringExtra("pack-dir");
        devPackKind = in.getStringExtra("pack-kind");
        devBackground = in.getIntExtra("test-background", 0);
    }

    /** The other disc's image from the system's picker (answered by takeDisc). */
    public void chooseDiscImage() {
        runOnUiThread(this::pickDisc);
    }

    /** The answer to chooseDiscImage, once ("" while there is none). */
    public String takeDisc() {
        return discAnswer.getAndSet("");
    }

    /** The game has the file it was last given as its other disc: kept, with its grant, for the
     *  next starts (the one kept before given back). */
    public void keepDisc() {
        runOnUiThread(() -> {
            String doc = discGiven;
            if (doc == null) {
                return;
            }
            String before = prefs().getString(DISC_DOC, null);
            if (before != null && !before.equals(doc) && !before.startsWith("/") && granted(Uri.parse(before))) {
                try {
                    getContentResolver().releasePersistableUriPermission(Uri.parse(before),
                                                                         Intent.FLAG_GRANT_READ_URI_PERMISSION);
                } catch (SecurityException e) {
                    Log.w(TAG, "discs: " + e);
                }
            }
            if (!doc.startsWith("/")) {
                try {
                    getContentResolver().takePersistableUriPermission(Uri.parse(doc), Intent.FLAG_GRANT_READ_URI_PERMISSION);
                } catch (SecurityException e) {
                    Log.w(TAG, "discs: the grant cannot be kept: " + e);
                }
            }
            prefs().edit().putString(DISC_DOC, doc).putString(DISC_NAME, discGivenName).commit();
            Log.i(TAG, "discs: " + discGivenName + " kept as the other disc");
        });
    }

    /** Device kind for XGSIGN v1 (1 phone, 2 tablet, 3 Android TV). */
    public String deviceKind() {
        UiModeManager uiMode = (UiModeManager) getSystemService(Context.UI_MODE_SERVICE);
        if (uiMode != null && uiMode.getCurrentModeType() == Configuration.UI_MODE_TYPE_TELEVISION) {
            return "3";
        }
        int sw = getResources().getConfiguration().smallestScreenWidthDp;
        return sw >= 600 ? "2" : "1";
    }

    /** Private staging folder inside getCacheDir() for shared save states (never getFilesDir()). */
    public String stateShareCacheDir() {
        File dir = new File(getCacheDir(), "shared-states");
        if (!dir.exists()) dir.mkdirs();
        return dir.getAbsolutePath();
    }

    private void cleanStateShareCaches() {
        StateShareProvider.clearTokens();
        for (String sub : new String[] {"shared-states", "saveas-states", "import-states"}) {
            File dir = new File(getCacheDir(), sub);
            File[] files = dir.listFiles();
            if (files != null) {
                for (File f : files) {
                    if (f.isFile()) f.delete();
                }
            }
        }
    }

    /** Shares a scrubbed save state staged inside cacheDir/shared-states/ via Android's share sheet. */
    public void shareState(String stagedPath, String displayName) {
        runOnUiThread(() -> {
            try {
                File staged = new File(stagedPath);
                // Delete any older staged files except this one.
                File dir = new File(getCacheDir(), "shared-states").getCanonicalFile();
                File canon = staged.getCanonicalFile();
                File[] files = dir.listFiles();
                if (files != null) {
                    for (File f : files) {
                        if (f.isFile() && !f.getCanonicalFile().equals(canon)) f.delete();
                    }
                }
                Uri uri = StateShareProvider.register(this, canon, displayName);
                Intent send = new Intent(Intent.ACTION_SEND);
                send.setType("application/octet-stream");
                send.putExtra(Intent.EXTRA_STREAM, uri);
                send.setClipData(ClipData.newRawUri(displayName, uri));
                send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivity(Intent.createChooser(send, displayName));
            } catch (Exception e) {
                Log.w(TAG, "share state failed", e);
                toast("Could not share save state.");
            }
        });
    }

    /** Saves a scrubbed staged save state to a location chosen with ACTION_CREATE_DOCUMENT. */
    public void saveStateAs(String stagedPath, String displayName) {
        runOnUiThread(() -> {
            if (pendingSaveAsFile != null) {
                pendingSaveAsFile.delete();
                pendingSaveAsFile = null;
            }
            File src = new File(stagedPath);
            File saveAsDir = new File(getCacheDir(), "saveas-states");
            if (!saveAsDir.exists()) saveAsDir.mkdirs();
            File moved = new File(saveAsDir, src.getName());
            if (src.renameTo(moved)) {
                pendingSaveAsFile = moved;
            } else {
                pendingSaveAsFile = src;
            }
            Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT);
            create.addCategory(Intent.CATEGORY_OPENABLE);
            create.setType("application/octet-stream");
            create.putExtra(Intent.EXTRA_TITLE, displayName != null && !displayName.isEmpty()
                    ? displayName : "Xenogears.xgs");
            try {
                startActivityForResult(create, SAVE_STATE_AS);
            } catch (Exception e) {
                Log.w(TAG, "save state as failed", e);
                if (pendingSaveAsFile != null) pendingSaveAsFile.delete();
                pendingSaveAsFile = null;
                toast("No file picker available.");
            }
        });
    }

    /** Prompts for an external .xgs file using ACTION_OPEN_DOCUMENT (no persistable grant). */
    public void importState() {
        runOnUiThread(() -> {
            Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            try {
                startActivityForResult(pick, IMPORT_STATE);
            } catch (Exception e) {
                Log.w(TAG, "import state failed", e);
                stateImportAnswer.set("error|No file picker available.");
            }
        });
    }

    public String takeImportedState() {
        return stateImportAnswer.getAndSet("");
    }

    private void finishSaveStateAs(Uri dest) {
        File src = pendingSaveAsFile;
        pendingSaveAsFile = null;
        if (src == null) return;
        if (dest == null) {
            src.delete();
            return;
        }
        new Thread(() -> {
            try (java.io.InputStream in = new java.io.FileInputStream(src);
                 java.io.OutputStream out = getContentResolver().openOutputStream(dest, "wt")) {
                if (out == null) throw new java.io.IOException("cannot open destination");
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                }
                out.flush();
                toast("Save state saved.");
            } catch (Exception e) {
                Log.w(TAG, "save state as stream failed", e);
                toast("Could not save file.");
            } finally {
                src.delete();
            }
        }, "xg-state-saveas").start();
    }

    /** Streams a user-chosen document into cacheDir/import-states/ enforcing a hard 64 MiB byte cap,
     *  ignoring OpenableColumns.SIZE and DISPLAY_NAME (hostile DocumentsProvider defense, T-14). */
    private void finishImportState(Uri src) {
        if (src == null) {
            stateImportAnswer.set("cancel|");
            return;
        }
        new Thread(() -> {
            File dir = new File(getCacheDir(), "import-states");
            if (!dir.exists()) dir.mkdirs();
            File staged = null;
            try {
                staged = File.createTempFile("import-", ".xgs", dir);
                long total = 0;
                try (java.io.InputStream in = getContentResolver().openInputStream(src);
                     java.io.OutputStream out = new java.io.FileOutputStream(staged)) {
                    if (in == null) {
                        staged.delete();
                        stateImportAnswer.set("error|This file could not be read.");
                        return;
                    }
                    byte[] buf = new byte[65536];
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        total += n;
                        if (total > STATE_IMPORT_MAX_BYTES) {
                            staged.delete();
                            stateImportAnswer.set("error|This save state file is too large.");
                            return;
                        }
                        out.write(buf, 0, n);
                    }
                    out.flush();
                }
                stateImportAnswer.set("ok|" + staged.getAbsolutePath());
            } catch (Exception e) {
                Log.w(TAG, "import state stream failed", e);
                if (staged != null) staged.delete();
                stateImportAnswer.set("error|This file could not be read.");
            }
        }, "xg-state-import").start();
    }

    /** The disc folder as the player knows it ("" when none is chosen). */
    public String discFolder() {
        String dir = devDiscsDir;
        if (dir != null) {
            return dir;
        }
        Uri tree = discTree();
        return tree == null ? "" : shownName(tree);
    }


    private static String shownName(Uri tree) {
        String id = DocumentsContract.getTreeDocumentId(tree);
        int colon = id.indexOf(':');
        return colon >= 0 && colon + 1 < id.length() ? id.substring(colon + 1) : id;
    }

    // A system toast can add the app icon. Keep these messages in the game's own window
    // so that they take neither keyboard focus nor touches from the game.
    private TextView feedback;
    private final Runnable hideFeedback = () -> feedback.setVisibility(View.GONE);

    private void toast(String text) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (feedback == null) {
                feedback = MenuLook.text(this, "", 16);
                feedback.setBackgroundResource(R.drawable.menu_message_frame);
                int x = MenuLook.dp(this, 24), y = MenuLook.dp(this, 16);
                feedback.setPadding(x, y, x, y);
                feedback.setMaxWidth(MenuLook.dp(this, 560));
                feedback.setFocusable(false);
                feedback.setClickable(false);
                feedback.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
                FrameLayout.LayoutParams layout = new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                    Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
                layout.setMargins(x, y, x, x);
                addContentView(feedback, layout);
            }
            feedback.removeCallbacks(hideFeedback);
            feedback.setVisibility(View.VISIBLE);
            feedback.setText(text);
            AccessibilityManager manager = getSystemService(AccessibilityManager.class);
            int timeout = manager != null
                ? manager.getRecommendedTimeoutMillis(3500, AccessibilityManager.FLAG_CONTENT_TEXT) : 3500;
            feedback.postDelayed(hideFeedback, timeout);
        });
    }

    @Override
    protected void onDestroy() {
        if (feedback != null) feedback.removeCallbacks(hideFeedback);
        super.onDestroy();
    }

    // The game has quit (port/src/system/quit.c): the activity finishes and its task leaves
    // the recent apps, so no dead picture of the game is left to come back to. The native
    // side ends the process right after.
    public void endTask() {
        runOnUiThread(this::finishAndRemoveTask);
    }

    // The Preparing screen (xg-kdpyg): a first start compiles the game's pipelines before its first
    // picture, up to a minute on some phones, the screen black till then. The game shows this then and
    // takes it away once a picture is up (port/src/gpu/vk.c preparingShow, through the game's thread);
    // the Connecting screen's look. A view in this activity's own window, over the game's surface, and
    // not a dialog: a first start's folder picker is in front while the game sets up behind it, and a
    // dialog's window came up over the picker there and took its Back (the start check, Android 13).
    // It takes no input: what is touched or pressed is the game's.
    private View preparing;

    public void showPreparing() {
        runOnUiThread(() -> {
            if (preparing != null || isFinishing() || isDestroyed()) return;
            preparing = getLayoutInflater().inflate(R.layout.preparing_graphics, null);
            addContentView(preparing, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                                                                 ViewGroup.LayoutParams.MATCH_PARENT));
            Log.i(TAG, "graphics: the Preparing screen shown");
        });
    }

    public void hidePreparing() {
        runOnUiThread(() -> {
            if (preparing == null) return;
            if (preparing.getParent() instanceof ViewGroup) ((ViewGroup) preparing.getParent()).removeView(preparing);
            preparing = null;
            Log.i(TAG, "graphics: the Preparing screen gone");
        });
    }

    private File netplayStatus;
    private boolean awayForNetplay;

    // The session runs in a second Activity. Its private status file uses
    // the same messages as the desktop session's stdout.
    public String startNetplay(String[] arguments, String[] options, String region) {
        // File creation calls into Android's native filesystem code, which
        // requires a Java-compatible stack under CheckJNI.
        CompletableFuture<String> statusPath = new CompletableFuture<>();
        runOnUiThread(() -> {
            try {
                netplayStatus = File.createTempFile("netplay-", ".log", getCacheDir());
            } catch (Exception e) {
                Log.w(TAG, "netplay: could not open the status file", e);
                statusPath.complete(null);
                return;
            }

            String path = netplayStatus.getAbsolutePath();
            // Let the game thread continue before starting the Activity, which
            // pauses the current Activity and its game thread.
            statusPath.complete(path);
            try {
                Intent session = new Intent(this, XgNetplayActivity.class);
                session.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                session.putExtra("netplay-arguments", arguments);
                session.putExtra("netplay-options", options);
                session.putExtra("netplay-status", path);
                session.putExtra("region", region);
                if (devDiscsDir != null) {
                    session.putExtra("discs-dir", devDiscsDir);
                }
                startActivity(session);
            } catch (Exception e) {
                Log.w(TAG, "netplay: could not open the session", e);
                netplayReturned();
            }
        });
        return statusPath.join();
    }

    private void netplayReturned() {
        XgNetplayActivity.reportReturn(netplayStatus);
        netplayStatus = null;
        awayForNetplay = false;
    }

    // SDL can still receive lifecycle events after a library failed to load.
    private static native void gameAway(boolean away);
    private boolean loaderReady;

    @Override
    public void loadLibraries() {
        super.loadLibraries();
        loaderReady = true;
    }

    @Override
    protected void onPause() {
        // Notify the watchdog before SDL can wait on the game thread.
        if (loaderReady) gameAway(true);
        if (netplayStatus != null) awayForNetplay = true;
        super.onPause();
    }

    public void stopNetplay() {
        runOnUiThread(() -> sendBroadcast(new Intent(XgNetplayActivity.STOP).setPackage(getPackageName())));
    }

    // The menu's Report a problem: the report screen (CrashReportActivity) over the game, with the
    // bug report form's address as the game filled it in. In a cleared task: a report screen still
    // open would only come to the front, with the report and the address it had. On the UI thread,
    // as the other actions (restartApp).
    public void reportProblem(String form) {
        runOnUiThread(() -> {
            Intent report = new Intent(CrashReportActivity.REPORT).setClass(this, CrashReportActivity.class);
            report.putExtra(CrashReportActivity.FORM, form);
            report.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            Log.i(TAG, "report: asked for in the menu");
            startActivity(report);
        });
    }

    // A change of engine (port/src/system/engine.c, xg-mrj.3.21): the app starts again in a
    // new process, whose loader loads the other engine's library. RestartActivity, in a process
    // of its own, ends this one and starts this activity with the same extras (a development
    // start's options and discs-dir too); the native side waits for the end. On the UI thread,
    // as the other actions: the game thread calls this on the game's own stack, where a call
    // into a native method with object arguments (Log, Binder) fails ART's JNI checks.
    public void restartApp() {
        restartApp(null);
    }

    public void restartApp(String start) {
        runOnUiThread(() -> {
            Intent again = new Intent(getIntent());
            engineStart.set(null);
            EngineStart.put(prefs(), again, start);
            again.removeExtra("discs-picker");
            again.removeExtra("pack-dir");
            again.removeExtra("test-background");
            Intent restart = new Intent(this, RestartActivity.class);
            restart.putExtra(RestartActivity.NEXT, again);
            restart.putExtra(RestartActivity.PID, android.os.Process.myPid());
            Log.i(TAG, "restart: the app starts again");
            startActivity(restart);
        });
    }

    // One request over the network (port/src/system/http.c, which calls this on the request's own
    // thread, never the UI thread, never the game's stack, and waits for the XgHttp's end). Uses
    // the INTERNET permission declared in app/src/main/AndroidManifest.xml (shared with online
    // play, achievements, and updates).
    public XgHttp http(String method, String url, String agent, String type, byte[] body, int limit,
                       boolean redirects, boolean local) {
        XgHttp request = new XgHttp(method, url, agent, type, body, limit, redirects, local);
        request.start();
        return request;
    }

    // ---- the in-app update's install (port/src/update/update_install.c, xg-4oq.14.5) -------
    //
    // The game downloads the newer release's APK into its own folder and checks it against the
    // signed manifest; then updateInstall hands it to Android through a PackageInstaller session,
    // read through the file the game has held open since it hashed it (a duplicate descriptor of
    // it, never the path, which could name another file by then: xg-89ft.78).
    // Android asks the player to confirm (the first time an install from this app is also to be
    // allowed: updateCanInstall, updateAllowInstalls), checks that the APK is signed with this
    // app's own key, and replaces the app, which ends this process; the player opens it again.
    // updateInstallState says how it went for the game to show: "" (nothing), "installing",
    // "waiting" (Android's confirmation is showing), "done", "failed:developer-verification:<reason>"
    // (Android's developer verification blocked it; the reason is Android's number: 0 unknown,
    // 1 no network to check over, 2 the developer is blocked), or "failed:<Android's words>" for any
    // other failure (update_install.c updateInstallRefusal puts both into words). Every
    // method returns at once and calls into no Binder: the game calls them on its own stack, where
    // ART aborts on a native call with object arguments (see restartApp). So whether installs are
    // allowed is read on the UI thread (at the start, when the app comes back, when asked) and the
    // last answer given.
    // Needs REQUEST_INSTALL_PACKAGES, which only a build with the updater asks for
    // (app/src/updater/AndroidManifest.xml).

    private static final String UPDATE_STATUS = "io.github.etheraura.xgport.UPDATE_STATUS";
    // The status's int extra when developer verification blocked the install. New in API 36.1, so
    // by its name here: the build stays on compileSdk 36.
    private static final String UPDATE_VERIFICATION_REASON =
            "android.content.pm.extra.DEVELOPER_VERIFICATION_FAILURE_REASON";
    private volatile String updateState = "";
    private volatile boolean updateAllowed;
    private boolean updateReceiving;

    private void readUpdateAllowed() {
        try {
            updateAllowed = getPackageManager().canRequestPackageInstalls();
        } catch (SecurityException e) {
            // A build without the updater does not declare REQUEST_INSTALL_PACKAGES, and Android
            // throws here for an app that targets 26 or later (measured on the Android 16
            // emulator: the activity died in onCreate). No updater: installs are not allowed.
            updateAllowed = false;
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (loaderReady) gameAway(false);
        if (awayForNetplay) {
            stopNetplay();
            netplayReturned();
        }
        readUpdateAllowed(); // back from the settings page updateAllowInstalls opened
    }

    public String updateCanInstall() {
        runOnUiThread(this::readUpdateAllowed);
        return updateAllowed ? "yes" : "no";
    }

    public void updateAllowInstalls() {
        runOnUiThread(() -> startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                Uri.parse("package:" + getPackageName()))));
    }

    public String updateInstallState() {
        return updateState;
    }

    // fd: the number of a descriptor of the checked APK (update_install.c: a duplicate of the held
    // one), this activity's from the moment this returns: installUpdate closes it. Pure Java here
    // (the game's stack, above); the descriptor is only adopted and read on the install's thread.
    public void updateInstall(String fd) {
        int descriptor = Integer.parseInt(fd); // a number that is not one: the game keeps and closes it
        updateState = "installing";
        runOnUiThread(() -> new Thread(() -> installUpdate(descriptor), "xg-update-apk").start());
    }

    /** A receiver for this app's own broadcasts only (the install's status, the netplay stop).
     *  Android 13 and later take RECEIVER_NOT_EXPORTED; Android 11 and 12 do not know the flag
     *  and would hand the receiver anyone's broadcast with its action, so there the sender must
     *  hold the app's own signature permission (AndroidManifest.xml, PRIVATE_BROADCAST), which
     *  only this app has: a broadcast this app sends, or a PendingIntent it made, carries it. */
    @android.annotation.SuppressLint("UnspecifiedRegisterReceiverFlag") // the flag is Android 13's
    void registerPrivateReceiver(android.content.BroadcastReceiver receiver, android.content.IntentFilter filter) {
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        } else {
            registerReceiver(receiver, filter, getPackageName() + ".PRIVATE_BROADCAST", null);
        }
    }

    private final android.content.BroadcastReceiver updateReceiver = new android.content.BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            int status = intent.getIntExtra(android.content.pm.PackageInstaller.EXTRA_STATUS,
                    android.content.pm.PackageInstaller.STATUS_FAILURE);
            String message = intent.getStringExtra(android.content.pm.PackageInstaller.EXTRA_STATUS_MESSAGE);
            Log.i(TAG, "update: install status " + status + (message != null ? ": " + message : ""));
            if (status == android.content.pm.PackageInstaller.STATUS_PENDING_USER_ACTION) {
                Intent confirm = RestartActivity.intentExtra(intent, Intent.EXTRA_INTENT);
                if (confirm != null) {
                    updateState = "waiting";
                    startActivity(confirm);
                } else {
                    updateState = "failed:Android asked for a confirmation it did not show";
                }
            } else if (status == android.content.pm.PackageInstaller.STATUS_SUCCESS) {
                updateState = "done";
            } else if (intent.hasExtra(UPDATE_VERIFICATION_REASON)) {
                // The status is STATUS_FAILURE_ABORTED, as when the player cancels: only this extra
                // tells them apart. Android's own message is in the log line above.
                updateState = "failed:developer-verification:" + intent.getIntExtra(UPDATE_VERIFICATION_REASON, 0);
            } else {
                updateState = "failed:" + (message != null ? message : "status " + status);
            }
        }
    };

    private void installUpdate(int descriptor) {
        // Read from its start at offsets of our own (pread): the game's held descriptor shares the
        // file offset with this duplicate, and its last hash left it at the end.
        try (ParcelFileDescriptor apk = ParcelFileDescriptor.adoptFd(descriptor)) {
            if (!updateReceiving) {
                registerPrivateReceiver(updateReceiver, new android.content.IntentFilter(UPDATE_STATUS));
                updateReceiving = true;
            }
            long size = apk.getStatSize();
            if (size <= 0) {
                throw new java.io.IOException("the held APK has no size (descriptor " + descriptor + ")");
            }
            android.content.pm.PackageInstaller installer = getPackageManager().getPackageInstaller();
            android.content.pm.PackageInstaller.SessionParams params = new android.content.pm.PackageInstaller.SessionParams(
                    android.content.pm.PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(getPackageName());
            params.setSize(size);
            // Without asking again, where Android allows it: this app updating itself once it is the
            // app that installed it (Android 12 and later; Android 11 always asks).
            if (Build.VERSION.SDK_INT >= 31) {
                params.setRequireUserAction(android.content.pm.PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
            }
            int id = installer.createSession(params);
            try (android.content.pm.PackageInstaller.Session session = installer.openSession(id)) {
                try (java.io.OutputStream out = session.openWrite("xenogears.apk", 0, size)) {
                    byte[] chunk = new byte[1 << 16];
                    for (long at = 0; at < size; ) {
                        int n = android.system.Os.pread(apk.getFileDescriptor(), chunk, 0,
                                (int) Math.min(chunk.length, size - at), at);
                        if (n <= 0) {
                            throw new java.io.IOException("the held APK ended at " + at + " of " + size + " bytes");
                        }
                        out.write(chunk, 0, n);
                        at += n;
                    }
                    session.fsync(out);
                }
                Intent status = new Intent(UPDATE_STATUS).setPackage(getPackageName());
                android.app.PendingIntent sender = android.app.PendingIntent.getBroadcast(this, id, status,
                        android.app.PendingIntent.FLAG_UPDATE_CURRENT | android.app.PendingIntent.FLAG_MUTABLE);
                Log.i(TAG, "update: installing the held APK (descriptor " + descriptor + ", " + size
                        + " bytes, session " + id + ")");
                session.commit(sender.getIntentSender());
            }
        } catch (Exception e) {
            Log.w(TAG, "update: install failed", e);
            updateState = "failed:" + e;
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == PICK_PACK) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                packCopy().start(data.getData(), packKind);
            }
            return;
        }
        if (requestCode == PICK_BIOS) {
            biosPicked(resultCode == RESULT_OK && data != null ? data.getData() : null);
            return;
        }
        if (requestCode == PICK_DISC) {
            discPicked(resultCode == RESULT_OK && data != null ? data.getData() : null);
            return;
        }
        if (requestCode == SAVE_STATE_AS) {
            finishSaveStateAs(resultCode == RESULT_OK && data != null ? data.getData() : null);
            return;
        }
        if (requestCode == IMPORT_STATE) {
            finishImportState(resultCode == RESULT_OK && data != null ? data.getData() : null);
            return;
        }
        if (requestCode != PICK_DISC_FOLDER) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        Uri tree = resultCode == RESULT_OK && data != null ? data.getData() : null;
        if (tree == null) {
            Log.i(TAG, "disc folder: none chosen");
            return;
        }
        try {
            getContentResolver().takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "disc folder: the grant cannot be kept: " + e);
        }
        // commit, not apply: a restart below ends this process right away
        prefs().edit().putString(DISC_TREE, tree.toString()).commit();
        Log.i(TAG, "disc folder: " + tree);
        if (mSDLThread != null && startedWithoutDisc) {
            // The first start: the game came up before the picker returned and has no disc. It
            // starts again with the folder, instead of waiting on its setup screen for the next start.
            Log.i(TAG, "disc folder: the game has no disc yet; starting again with this folder");
            restartApp();
            return;
        }
        if (devDiscsPicker || mSDLThread != null) {
            toast("Disc folder: " + shownName(tree) + " (from the next start)");
        }
    }

    private SharedPreferences prefs() {
        return getSharedPreferences(PREFS, MODE_PRIVATE);
    }

    /** The chosen folder, while its grant is still held. */
    private Uri discTree() {
        String saved = prefs().getString(DISC_TREE, null);
        if (saved == null) {
            return null;
        }
        Uri tree = Uri.parse(saved);
        for (UriPermission p : getContentResolver().getPersistedUriPermissions()) {
            if (p.getUri().equals(tree) && p.isReadPermission()) {
                return tree;
            }
        }
        return null;
    }

    /** A file or folder the scans pass over (xg-hmz8c, GitHub #16): a hidden one, as Android's own
     *  copies are named: a file in the trash (".trashed-TIME-NAME", kept 30 days in the folder it was
     *  deleted from) or one still being written (".pending-TIME-NAME"), and folders such as
     *  ".thumbnails". Either could otherwise be taken for the disc and survives a reinstall. */
    private static boolean hidden(String name) {
        return name == null || name.isEmpty() || name.charAt(0) == '.';
    }

    /** A folder's entries in the order the scans read them: by name, so the same folder gives the same
     *  disc at every start (the Storage Access Framework's listing has no order of its own, and the
     *  loader keeps the first whole copy of each disc). */
    private static final java.util.Comparator<String> BY_NAME =
        java.util.Comparator.comparing((String s) -> s.toLowerCase(Locale.ROOT)).thenComparing(s -> s);

    // Keep an unreadable image in the setup list, but never give it a descriptor or use it for boot.
    private static void unreadableImage(ArrayList<String> args, String name) {
        args.add("--unreadable-image");
        args.add(name);
    }

    /** As scan, from a folder the app reads directly (tests: its own storage). */
    private void scanFiles(File folder, String prefix, int depth, ArrayList<String> args, FoundBios found) {
        File[] files = folder.listFiles();
        if (files == null) return;
        java.util.Arrays.sort(files, (a, b) -> BY_NAME.compare(a.getName(), b.getName()));
        for (File f : files) {
            if (hidden(f.getName())) {
                continue;
            }
            if (f.isDirectory()) {
                if (depth < 1) {
                    scanFiles(f, prefix + f.getName() + "/", depth + 1, args, found);
                }
                continue;
            }
            String lower = f.getName().toLowerCase(Locale.ROOT);
            boolean image = isImageName(lower) && f.length() >= 100_000_000L;
            boolean bios = lower.endsWith(".bin") && f.length() == BIOS_SIZE;
            if (bios && found.name == null) {
                found.file = f;
                found.name = prefix + f.getName();
            }
            if (!image || args == null) {
                continue;
            }
            try (ParcelFileDescriptor pfd = ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY)) {
                int fd = pfd.detachFd();
                args.add("--image");
                args.add(fd + ":" + prefix + f.getName());
            } catch (Exception e) {
                unreadableImage(args, prefix + f.getName());
                Log.w(TAG, "discs: " + f + ": " + e);
            }
        }
    }

    /** A row of a folder's listing (scan). */
    private static final class Row {
        final String id, name, mime;
        final long size;

        Row(String id, String name, String mime, long size) {
            this.id = id;
            this.name = name;
            this.mime = mime;
            this.size = size;
        }
    }

    /** Images (.bin, .iso, .img, .chd, .pbp of 100 MB or more) in the folder and one folder down, by
     *  name and leaving out hidden files and folders, as "--image fd:name" arguments (none opened when
     *  args is null), and the first BIOS image (a 512 KB .bin) into found. */
    private void scan(ContentResolver cr, Uri tree, String docId, String prefix, int depth, ArrayList<String> args,
                      FoundBios found) {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId);
        String[] columns = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
                            Document.COLUMN_SIZE};
        ArrayList<Row> rows = new ArrayList<>();
        try (Cursor c = cr.query(children, columns, null, null, null)) {
            while (c != null && c.moveToNext()) {
                String name = c.getString(1);
                if (hidden(name)) {
                    if (args != null && name != null && isImageName(name.toLowerCase(Locale.ROOT))) {
                        Log.i(TAG, "disc folder: " + prefix + name + " left out (a hidden file)");
                    }
                    continue;
                }
                rows.add(new Row(c.getString(0), name, c.getString(2), c.isNull(3) ? -1 : c.getLong(3)));
            }
        } catch (Exception e) {
            Log.w(TAG, "disc folder: " + e);
        }
        rows.sort((a, b) -> BY_NAME.compare(a.name, b.name));
        for (Row row : rows) {
            String lower = row.name.toLowerCase(Locale.ROOT);
            boolean image = args != null && isImageName(lower) && (row.size < 0 || row.size >= 100_000_000L);
            try {
                if (Document.MIME_TYPE_DIR.equals(row.mime)) {
                    if (depth < 1) {
                        scan(cr, tree, row.id, prefix + row.name + "/", depth + 1, args, found);
                    }
                    continue;
                }
                boolean bios = lower.endsWith(".bin") && row.size == BIOS_SIZE;
                if (bios && found.name == null) {
                    found.doc = DocumentsContract.buildDocumentUriUsingTree(tree, row.id);
                    found.name = prefix + row.name;
                }
                if (!image) continue;
                try (ParcelFileDescriptor pfd = cr.openFileDescriptor(
                         DocumentsContract.buildDocumentUriUsingTree(tree, row.id), "r")) {
                    if (pfd == null) {
                        unreadableImage(args, prefix + row.name);
                        continue;
                    }
                    // Some providers omit COLUMN_SIZE but do supply a size on the opened file.
                    long size = row.size < 0 ? pfd.getStatSize() : row.size;
                    if (size >= 0 && size < 100_000_000L) continue;
                    int fd = pfd.detachFd();
                    args.add("--image");
                    args.add(fd + ":" + prefix + row.name);
                }
            } catch (Exception e) {
                if (image) unreadableImage(args, prefix + row.name);
                Log.w(TAG, "disc folder: " + prefix + row.name + ": " + e);
            }
        }
    }
}
