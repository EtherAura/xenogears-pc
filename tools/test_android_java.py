#!/usr/bin/env python3
"""Run the refresh mode picker and the copy of a picture into the gallery with a JDK, and check
the activity's display callbacks.

With the Android SDK and SDL sources, compile all the app's Java together as well.

    python tools/test_android_java.py [--sdk DIR] [--sdl-java DIR]
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "port/android/app/src"
PACKAGE = "io.github.etheraura.xgport"
MAIN = APP / "main/java" / PACKAGE.replace(".", "/")
SDL = "build/android/src/SDL3-*/android-project/app/src/main/java/org/libsdl/app"

DRIVER = """package io.github.etheraura.xgport;
public final class Driver {
    private static final int W = 1920, H = 1080;

    private static void check(int expected, int[] ids, int[] widths, int[] heights, float... rates) {
        int id = RefreshMode.pick(W, H, ids, widths, heights, rates);
        if (id != expected) {
            throw new AssertionError(java.util.Arrays.toString(rates) + " expected " + expected + ", got " + id);
        }
    }

    public static void main(String[] args) {
        int[] ids = {7, 13}, widths = {W, W}, heights = {H, H};
        check(25, new int[]{7, 13, 25}, new int[]{W, W, W}, new int[]{H, H, H}, 120f, 90f, 60f);
        check(13, ids, widths, heights, 59.94f, 60f);
        check(7, ids, widths, heights, 60f, 59.94f);
        check(13, ids, widths, heights, 59.8f, 60.1f);
        check(7, ids, widths, heights, 59.94f, 90f);
        check(13, ids, new int[]{1280, W}, heights, 60f, 59.94f);
        check(0, ids, new int[]{1280, W}, new int[]{H, 720}, 60f, 60f);
        check(0, ids, widths, heights, 50f, 90f);
        check(0, ids, widths, heights, 59.7f, 60.3f);
        check(0, new int[0], new int[0], new int[0]);
        check(0, new int[]{7}, new int[]{W}, new int[]{H}, 120f);
    }
}
"""


# What PictureSave asks of the system, for a gallery in the driver's memory.
SYSTEM = {
    "android/content/ContentResolver": """package android.content;
import android.net.Uri;
public abstract class ContentResolver {
    public abstract Uri insert(Uri to, ContentValues values);
    public abstract java.io.OutputStream openOutputStream(Uri entry, String mode);
    public abstract int update(Uri entry, ContentValues values, String where, String[] args);
    public abstract int delete(Uri entry, String where, String[] args);
    public abstract android.database.Cursor query(Uri entry, String[] columns, String where, String[] args,
                                                  String order);
}
""",
    "android/content/ContentValues": """package android.content;
public final class ContentValues {
    public final java.util.Map<String, Object> map = new java.util.HashMap<>();
    public void put(String key, String value) { map.put(key, value); }
    public void put(String key, Integer value) { map.put(key, value); }
    public void clear() { map.clear(); }
}
""",
    "android/database/Cursor": """package android.database;
public interface Cursor extends java.io.Closeable {
    boolean moveToFirst();
    String getString(int column);
    void close();
}
""",
    "android/net/Uri": """package android.net;
public final class Uri {
    public final Object of;
    public Uri(Object of) { this.of = of; }
}
""",
    "android/provider/MediaStore": """package android.provider;
public final class MediaStore {
    public static final String VOLUME_EXTERNAL_PRIMARY = "primary";
    public static final class Images {
        public static final class Media {
            public static final String DISPLAY_NAME = "name", MIME_TYPE = "type", RELATIVE_PATH = "path",
                                       IS_PENDING = "pending";
            public static android.net.Uri getContentUri(String volume) { return new android.net.Uri(volume); }
        }
    }
}
""",
    "android/util/Log": """package android.util;
public final class Log {
    public static int i(String tag, String text) { return 0; }
    public static int w(String tag, String text) { return 0; }
}
""",
}

PICTURE_DRIVER = """package io.github.etheraura.xgport;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.CountDownLatch;

public final class PictureDriver {
    private static final long DAY = 24L * 60 * 60 * 1000;

    /** The entries with their columns and bytes; one step that goes wrong, or one entry that takes its time. */
    private static final class Gallery extends ContentResolver {
        final List<Map<String, Object>> entries = new CopyOnWriteArrayList<>();
        volatile String wrong = "", slow = "";
        volatile File file;
        final CountDownLatch go = new CountDownLatch(1);

        private boolean step(String name) {
            if (wrong.equals(name + " throws")) {
                throw new IllegalStateException(name);
            }
            return !wrong.equals(name);
        }

        @SuppressWarnings("unchecked")
        private static Map<String, Object> entry(Uri uri) {
            return (Map<String, Object>) uri.of;
        }

        @Override
        public Uri insert(Uri to, ContentValues values) {
            if (!step("insert")) {
                return null;
            }
            Map<String, Object> entry = new HashMap<>(values.map);
            for (Map<String, Object> other : entries) {
                if (other.get("name").equals(entry.get("name"))) {
                    entry.put("name", "another " + entry.get("name"));
                }
            }
            entry.put("volume", to.of);
            entries.add(entry);
            return new Uri(entry);
        }

        @Override
        public OutputStream openOutputStream(Uri uri, String mode) {
            Map<String, Object> entry = entry(uri);
            if (!step("open")) {
                return null;
            }
            if (entry.get("name").equals(slow)) {
                try {
                    go.await();
                } catch (InterruptedException e) {
                    throw new IllegalStateException(e);
                }
            }
            return new ByteArrayOutputStream() {
                @Override
                public void write(byte[] bytes, int from, int count) {
                    step("write");
                    super.write(bytes, from, count);
                }

                @Override
                public void close() throws IOException {
                    if (!step("close")) {
                        throw new IOException("close");
                    }
                    entry.put("bytes", toString());
                    entry.put("written while pending", entry.get("pending"));
                    if (!step("move")) {
                        file.delete();
                    }
                }
            };
        }

        @Override
        public int update(Uri uri, ContentValues values, String where, String[] args) {
            if (!step("update") || wrong.equals("delete throws")) {
                return 0;
            }
            entry(uri).putAll(values.map);
            return 1;
        }

        @Override
        public int delete(Uri uri, String where, String[] args) {
            entries.removeIf(entry -> entry == uri.of);
            step("delete");
            return 1;
        }

        @Override
        public Cursor query(Uri uri, String[] columns, String where, String[] args, String order) {
            if (!step("query")) {
                return null;
            }
            return new Cursor() {
                @Override
                public boolean moveToFirst() {
                    return true;
                }

                @Override
                public String getString(int column) {
                    return (String) entry(uri).get(columns[column]);
                }

                @Override
                public void close() {}
            };
        }
    }

    private static void check(boolean ok, String what) {
        if (!ok) {
            throw new AssertionError(what);
        }
    }

    private static File write(File file, String text) throws IOException {
        file.getParentFile().mkdirs();
        Files.write(file.toPath(), text.getBytes());
        return file;
    }

    private static String answer(PictureSave save) throws InterruptedException {
        for (int i = 0; i < 2000; i++) {
            String text = save.take();
            if (!text.isEmpty()) {
                return text;
            }
            Thread.sleep(5);
        }
        throw new AssertionError("no answer");
    }

    private static void paths(File top, File cache) throws Exception {
        File in = write(new File(cache, "in.png"), "in"), out = write(new File(top, "out.png"), "out");
        check(in.getCanonicalFile().equals(PictureSave.inside(cache, in.getPath())), "a file in the cache folder");
        File link = new File(cache, "link.png");
        Files.createSymbolicLink(link.toPath(), out.toPath());
        String[] refused = {
            out.getPath(), link.getPath(), write(new File(top, "cache2/in.png"), "beside").getPath(),
            cache + "/../out.png", cache + "/../cache/in.png", cache + "/none.png", "", null,
            cache.getPath(), write(new File(cache, "folder.png/in.txt"), "in").getParent(),
        };
        for (String path : refused) {
            check(PictureSave.inside(cache, path) == null, "taken: " + path);
        }
        Gallery gallery = new Gallery();
        PictureSave save = new PictureSave(gallery, cache);
        save.save(out.getPath());
        check(answer(save).startsWith("error|") && gallery.entries.isEmpty() && out.isFile(), "a file outside");
    }

    private static void copies(File cache) throws Exception {
        Gallery gallery = new Gallery();
        PictureSave save = new PictureSave(gallery, cache);
        check(save.take().isEmpty(), "an answer to nothing");
        File file = gallery.file = new File(cache, "day 001.png");
        char[] text = new char[200000];
        java.util.Arrays.fill(text, 'x');
        String picture = new String(text);
        for (String name : new String[] {"day 001.png", "another day 001.png"}) {
            save.save(write(file, picture).getPath());
            check(answer(save).equals("ok|" + name) && save.take().isEmpty(), "one answer: " + name);
            check(!file.exists(), "the app's own file is left");
        }
        Map<String, Object> entry = gallery.entries.get(0);
        check(gallery.entries.size() == 2 && entry.get("volume").equals("primary")
              && entry.get("name").equals("day 001.png") && entry.get("type").equals("image/png")
              && entry.get("path").equals("Pictures/Xenogears"), "the entry's columns: " + entry.keySet());
        check(entry.get("bytes").equals(picture), "the entry's bytes");
        check(entry.get("written while pending").equals(1) && entry.get("pending").equals(0), "pending");

        gallery.entries.clear();
        for (String wrong : new String[] {"insert", "insert throws", "open", "open throws", "write throws", "close",
                                          "move", "update", "update throws", "delete throws"}) {
            gallery.wrong = wrong;
            save.save(write(file, picture).getPath());
            String said = answer(save);
            check(said.startsWith("error|"), wrong + ": " + said);
            check(gallery.entries.isEmpty(), wrong + ": an entry is left");
            check(file.exists() != wrong.equals("move"), wrong + ": the app's own file is gone");
        }
        for (String wrong : new String[] {"query", "query throws"}) {
            gallery.wrong = wrong;
            save.save(write(file, picture).getPath());
            check(answer(save).equals("ok|day 001.png") && !file.exists(), wrong);
        }

        // Two on their way, the first a slow one: both are there before the game asks.
        gallery.entries.clear();
        gallery.wrong = "";
        gallery.slow = "day 001.png";
        File second = new File(cache, "day 002.png");
        save.save(write(file, picture).getPath());
        save.save(write(second, "second").getPath());
        Thread.sleep(50);
        check(save.take().isEmpty(), "an answer before the first picture's");
        gallery.go.countDown();
        for (int i = 0; second.exists() && i < 2000; i++) {
            Thread.sleep(5);
        }
        check(answer(save).equals("ok|day 001.png") && answer(save).equals("ok|day 002.png"), "two answers in order");
        check(save.take().isEmpty() && gallery.entries.size() == 2, "two pictures");
    }

    private static void clean(File cache) throws IOException {
        long now = System.currentTimeMillis();
        File old = write(new File(cache, "old.png"), "old"), young = write(new File(cache, "new.png"), "new");
        File other = write(new File(cache, "old.xgs"), "old"), deep = write(new File(cache, "sub/old.png"), "old");
        File folder = write(new File(cache, "folder.png/in.txt"), "in").getParentFile();
        for (File f : new File[] {old, other, deep, folder}) {
            check(f.setLastModified(now - DAY - 60000), "a file's time");
        }
        check(young.setLastModified(now - DAY + 60000), "a file's time");
        PictureSave.clean(cache, now);
        check(!old.exists() && young.isFile() && other.isFile() && deep.isFile() && folder.isDirectory(),
              "old PNG files alone are cleared");
        PictureSave.clean(new File(cache, "none"), now);
    }

    public static void main(String[] args) {
        File top = new File(args[0]), cache = new File(top, "cache");
        try {
            paths(top, cache);
            copies(cache);
            clean(cache);
        } catch (Throwable e) {
            e.printStackTrace();
            System.exit(1); // a copy may still wait in its thread
        }
    }
}
"""


def java_code(path: Path) -> str:
    """Ignore comments and literals when looking for calls, braces and resource names."""
    return re.sub(r"""//[^\n]*|/\*.*?\*/|"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'""",
                  " ", path.read_text(encoding="utf-8"), flags=re.S)


def block(code: str, start: int, name: str) -> str:
    """From just after an opening brace to the one that closes it."""
    depth = 1
    for i in range(start, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[start:i]
    raise AssertionError(f"unclosed {name}")


def method(code: str, name: str) -> str:
    signature = re.search(rf"\bvoid\s+{name}\s*\([^)]*\)\s*{{", code)
    if not signature:
        raise AssertionError(f"missing {name} in XgActivity")
    return block(code, signature.end(), f"{name} in XgActivity")


def check_activity() -> None:
    code = java_code(MAIN / "XgActivity.java")
    create = method(code, "onCreate")
    if not 0 <= create.find("EngineStart.take(") < create.find("CrashReportActivity.offer("):
        raise AssertionError("Consume the engine restart before the crash report can end this process")
    if "EngineStart.put(" not in code or "engineStart.getAndSet(null)" not in code:
        raise AssertionError("Pass the engine choice to SDL once")
    for name in ("onCreate", "onConfigurationChanged", "onDisplayChanged", "onStart"):
        if not re.search(r"\brequestGameRefreshRate\s*\(\s*\)\s*;", method(code, name)):
            raise AssertionError(f"{name} must call requestGameRefreshRate")
    listener = re.search(r"\bregisterDisplayListener\s*\(\s*(\w+)\s*,", method(code, "onStart"))
    if not listener:
        raise AssertionError("onStart must register a display listener")
    if not re.search(rf"\bunregisterDisplayListener\s*\(\s*{listener[1]}\s*\)", method(code, "onStop")):
        raise AssertionError(f"onStop must unregister {listener[1]}")


def check_disc_setup() -> None:
    """Check the bridge to the native disc tests. Only the game's verifier knows when no disc works."""
    activity = java_code(MAIN / "XgActivity.java")
    native = ROOT / "port/src"
    images = (native / "system/android.c").read_text(encoding="utf-8")
    images = images.split("const char* androidImagesLeftOut(void) {", 1)[1].split("\n}", 1)[0]
    menu = (native / "ui/sections.cpp").read_text(encoding="utf-8")
    opened = menu.split("void discSetupOpened(", 1)[1].split("snprintf(setup.first,", 1)[0]
    problems = []
    if not re.search(r'disc = cdDiscSectorCount\(\) != 0;.*cdSetupLeftOut\([^\n]*disc \? NULL : portDataRegionName\(\)', images,
                     re.S):
        problems.append("the verifier needs the running release for wrong-region images, and only while no disc works: "
                        "the other release's discs beside a working one give its voices and texts")
    if not re.search(r'if \(noDisc\)\s*\{[^}]*first = nullptr;', opened):
        problems.append("setup would show a saved Android descriptor such as 55555 after permission loss")
    if ('androidActivityAction("noDiscAtStart")' not in opened or "noDiscAtStart" not in activity
            or "startedWithoutDisc = true" not in method(activity, "noDiscAtStart")
            or not re.search(r'startedWithoutDisc\)\s*\{[^}]*restartApp\(\)', method(activity, "onActivityResult"))):
        problems.append("a readable file that fails verification must still allow a folder restart")
    assert not problems, problems


def check_picture_text() -> None:
    """No half picture in the gallery: pending while written, and removed again when anything goes wrong."""
    code = java_code(MAIN / "PictureSave.java")
    writing = code.find("openOutputStream")
    for value, there in ((1, code[:writing]), (0, code[writing:])):
        if not re.search(rf"\bput\s*\(\s*(?:\w+\.)*IS_PENDING\s*,\s*{value}\s*\)", there):
            raise AssertionError(f"PictureSave must set IS_PENDING to {value} {'after' if value == 0 else 'before'} "
                                 "the picture is written")
    failed = re.search(r"\bcatch\s*\(\s*Exception\s+\w+\s*\)\s*{", code[writing:])
    if not failed or not re.search(r"\bdelete\s*\(\s*entry\s*,",
                                   block(code, writing + failed.end(), "catch in PictureSave")):
        raise AssertionError("PictureSave must delete the entry when anything goes wrong")
    # The game finds these two by name.
    activity = java_code(MAIN / "XgActivity.java")
    calls = (ROOT / "port/src/system/android.c").read_text(encoding="utf-8")
    for name, declared in (("savePicture", r"void\s+savePicture\s*\(\s*String\s+\w+\s*\)"),
                           ("takePictureResult", r"String\s+takePictureResult\s*\(\s*\)")):
        if f'("{name}"' not in calls or not re.search(rf"\bpublic\s+{declared}", activity):
            raise AssertionError(f"android.c must call XgActivity's public {name}")


def run_restart(out: Path) -> None:
    """Exercise the app's private restart choice against saved and copied task intents."""
    sources = [MAIN / "EngineStart.java"]
    for name, text in {
        "android/content/Intent": """package android.content;
public class Intent {
    public static final int FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY = 1;
    public int flags;
    public String value;
    public int getFlags() { return flags; }
    public void setFlags(int n) { flags = n; }
    public void putExtra(String key, String v) { value = v; }
    public void removeExtra(String key) { value = null; }
    public String getStringExtra(String key) { return value; }
}""",
        "android/content/SharedPreferences": """package android.content;
public class SharedPreferences {
    public String value;
    public String getString(String key, String fallback) { return value; }
    public SharedPreferences edit() { return this; }
    public SharedPreferences putString(String key, String s) { value = s; return this; }
    public SharedPreferences remove(String key) { value = null; return this; }
    public boolean commit() { return true; }
}""",
        "RestartDriver": f"""package {PACKAGE};
import android.content.*;
class RestartDriver {{
    public static void main(String[] args) {{
        SharedPreferences p = new SharedPreferences();
        Intent i = new Intent(), copy = new Intent();
        for (String start : new String[] {{"debug", "scene,1,0,0,1,0,1,2,0"}}) {{
            i.flags = Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY;
            EngineStart.put(p, i, start);
            copy.value = i.value; // what Android can still have after the process is gone
            assert start.equals(EngineStart.take(p, i, false));
            assert i.value == null && p.value == null;
            assert EngineStart.take(p, copy, false) == null;
            EngineStart.put(p, i, start);
            i.flags = Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY;
            assert EngineStart.take(p, i, false) == null && p.value == null;
            EngineStart.put(p, i, start);
            assert EngineStart.take(p, i, true) == null && p.value == null;
            EngineStart.put(p, i, start);
            copy.value = i.value;
            EngineStart.put(p, i, start);
            assert EngineStart.take(p, copy, false) == null;
            EngineStart.put(p, i, start);
            EngineStart.put(p, i, null);
            assert i.value == null && p.value == null;
        }}
    }}
}}"""
    }.items():
        source = out / f"{name}.java"
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_text(text, encoding="utf-8")
        sources.append(source)
    subprocess.run(["javac", "-d", out, *sources], check=True)
    subprocess.run(["java", "-ea", "-cp", out, PACKAGE + ".RestartDriver"], check=True)


def run_picture(out: Path) -> None:
    """PictureSave with SYSTEM in Android's place."""
    sources = [MAIN / "PictureSave.java"]
    for name, text in (SYSTEM | {PACKAGE.replace(".", "/") + "/PictureDriver": PICTURE_DRIVER}).items():
        source = out / "source" / f"{name}.java"
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_text(text, encoding="utf-8")
        sources.append(source)
    subprocess.run(["javac", "-encoding", "UTF-8", "-d", out / "classes", *sources], check=True)
    subprocess.run(["java", "-cp", out / "classes", PACKAGE + ".PictureDriver", out / "files"], check=True)


def write_resources(sources: list[Path], path: Path) -> None:
    """Stand in for Gradle's R. The SDK supplies android.R."""
    resources: dict[str, set[str]] = {}
    for source in sources:
        for kind, name in re.findall(r"(?<!android\.)\bR\.(\w+)\.(\w+)", java_code(source)):
            resources.setdefault(kind, set()).add(name)
    lines = [f"package {PACKAGE};", "public final class R {"]
    value = 1
    for kind, names in sorted(resources.items()):
        lines.append(f"    public static final class {kind} {{")
        for name in sorted(names):
            lines.append(f"        public static final int {name} = {value};")
            value += 1
        lines.append("    }")
    lines.append("}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def compile_app(out: Path, sdk: Path | None, sdl_java: Path | None) -> None:
    # Use just one SDL source tree if several versions were built.
    folders = [sdl_java] if sdl_java else sorted(ROOT.glob(SDL), reverse=True)
    for folder in folders:
        sdl = sorted(folder.rglob("*.java"))
        if sdl:
            break
    else:
        print("test_android_java: app compile skipped (missing SDL Java sources, see --sdl-java)")
        return
    if sdk is None:
        sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    jar = sdk / "platforms/android-36/android.jar"
    if not jar.is_file():
        print("test_android_java: app compile skipped (missing Android SDK platform 36, see --sdk)")
        return

    app = sorted(APP.rglob("*.java"))
    resource = out / "R.java"
    write_resources(app, resource)
    subprocess.run(["javac", "-encoding", "UTF-8", "-cp", jar, "-d", out, *app, *sdl, resource], check=True)
    print("test_android_java: app compiled with SDL and Android SDK platform 36")


def available(tool: str) -> bool:
    # A system launcher can still be on PATH when its JDK is missing.
    return bool(shutil.which(tool)) and subprocess.run([tool, "-version"], capture_output=True).returncode == 0


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--sdk", type=Path, metavar="DIR", help="Android SDK (default ANDROID_HOME or ~/Android/sdk)")
    parser.add_argument("--sdl-java", type=Path, metavar="DIR", help="SDL's org/libsdl/app Java source folder")
    args = parser.parse_args()
    check_activity()
    print("test_android_java: display callbacks passed")
    check_disc_setup()
    print("test_android_java: disc setup callbacks passed")
    check_picture_text()
    print("test_android_java: PictureSave's text passed")
    unavailable = [tool for tool in ("javac", "java") if not available(tool)]
    if unavailable:
        print(f"test_android_java: skipped: {', '.join(unavailable)} unavailable for RefreshMode, PictureSave and "
              "app compile")
        return

    with tempfile.TemporaryDirectory(dir=ROOT) as folder:
        out = Path(folder)
        driver = out / "Driver.java"
        driver.write_text(DRIVER, encoding="utf-8")
        subprocess.run(["javac", "-encoding", "UTF-8", "-d", out, MAIN / "RefreshMode.java", driver], check=True)
        subprocess.run(["java", "-cp", out, PACKAGE + ".Driver"], check=True)
        print("test_android_java: RefreshMode passed")
        run_restart(out / "restart")
        print("test_android_java: engine restart passed")
        run_picture(out / "picture")
        print("test_android_java: PictureSave passed")
        compile_app(out, args.sdk, args.sdl_java)


if __name__ == "__main__":
    main()
