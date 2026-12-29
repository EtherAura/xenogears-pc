// A picture of the game into the phone's gallery: the game writes a PNG file
// into the app's cache folder and hands over its path (port/src/system/
// picturefile.c, XgActivity.savePicture). It is copied into the system's
// pictures (MediaStore: Pictures/Xenogears on the first shared storage) on a
// thread of its own, then the file goes. An app needs no permission to add
// pictures of its own, and nothing is read from the gallery but the name that
// such an entry got.
//
// The entry is pending while it is written, so other apps see a whole picture
// or none. Anything that goes wrong removes it again and leaves the file: the
// game then moves that into its own folder. It does the same when it has had no
// answer for 20 seconds, so a copy that ends later finds its file gone, and its
// entry is removed too.
//
// The pictures are copied one after the other: the answers (take) come in the
// order the files were handed over, one for each, and wait until the game asks:
// "ok|NAME" (the entry's: the system numbers a name that is there already) or
// "error|WHY".
package io.github.etheraura.xgport;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.provider.MediaStore;
import android.provider.MediaStore.Images.Media;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayDeque;

final class PictureSave {
    private static final String TAG = "xenogears";
    private static final String FOLDER = "Pictures/Xenogears";
    private static final long DAY = 24L * 60 * 60 * 1000;

    private final ContentResolver cr;
    private final File cache; // the app's cache folder
    private final ArrayDeque<String> waiting = new ArrayDeque<>(); // paths
    private final ArrayDeque<String> answers = new ArrayDeque<>();
    private boolean running;

    PictureSave(ContentResolver cr, File cache) {
        this.cr = cr;
        this.cache = cache;
    }

    /** The PNG file at path into the gallery; the answer comes later (take). */
    synchronized void save(String path) {
        if (!running) {
            // Started before the path is queued: without a thread the caller hears so, and no answer is owed.
            new Thread(this::copyWaiting, "picture-save").start();
            running = true;
        }
        waiting.add(path);
    }

    /** The next answer, once ("" while there is none). */
    synchronized String take() {
        String answer = answers.poll();
        return answer != null ? answer : "";
    }

    private synchronized String next() {
        String path = waiting.poll();
        running = path != null;
        return path;
    }

    private synchronized void answer(String text) {
        answers.add(text);
        Log.i(TAG, "pictures: " + text);
    }

    private void copyWaiting() {
        String path;
        while ((path = next()) != null) {
            answer(copy(path));
        }
    }

    /** The file that path names when it is one in the folder cache, else null. */
    static File inside(File cache, String path) {
        if (path == null || path.isEmpty()) {
            return null;
        }
        for (String part : path.split("/")) {
            if (part.equals("..")) {
                return null;
            }
        }
        try {
            File file = new File(path).getCanonicalFile(); // a link leads out of the folder too
            boolean in = file.getPath().startsWith(cache.getCanonicalPath() + File.separator);
            return in && file.isFile() ? file : null;
        } catch (IOException e) {
            return null;
        }
    }

    private String copy(String path) {
        File file = inside(cache, path);
        if (file == null) {
            return "error|no file of the app's cache folder: " + path;
        }
        Uri entry = null;
        try {
            ContentValues values = new ContentValues();
            values.put(Media.DISPLAY_NAME, file.getName());
            values.put(Media.MIME_TYPE, "image/png");
            values.put(Media.RELATIVE_PATH, FOLDER);
            values.put(Media.IS_PENDING, 1);
            entry = cr.insert(Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY), values);
            if (entry == null) {
                throw new IOException("the gallery made no entry");
            }
            byte[] buf = new byte[1 << 16];
            try (InputStream in = new FileInputStream(file); OutputStream out = cr.openOutputStream(entry, "w")) {
                if (out == null) {
                    throw new IOException("the gallery's entry cannot be written");
                }
                int n;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                }
            }
            if (!file.isFile()) {
                throw new IOException("the game has moved the picture");
            }
            values.clear();
            values.put(Media.IS_PENDING, 0);
            if (cr.update(entry, values, null, null) < 1) {
                throw new IOException("the gallery does not show the entry");
            }
        } catch (Exception e) {
            if (entry != null) {
                try {
                    cr.delete(entry, null, null);
                } catch (RuntimeException e2) {
                    Log.w(TAG, "pictures: cannot remove an unfinished entry: " + e2);
                }
            }
            return "error|" + e;
        }
        if (!file.delete()) {
            Log.w(TAG, "pictures: cannot remove " + file);
        }
        return "ok|" + name(entry, file.getName());
    }

    /** The name the entry has, or given when the gallery does not say. */
    private String name(Uri entry, String given) {
        try (Cursor c = cr.query(entry, new String[] {Media.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && c.getString(0) != null) {
                return c.getString(0);
            }
        } catch (RuntimeException e) {
            Log.w(TAG, "pictures: no name: " + e);
        }
        return given;
    }

    /** At a start: PNG files more than a day old go from the cache folder, pictures that were on their way when
     *  the app ended. Nothing else there is touched. */
    static void clean(File cache, long now) {
        File[] files = cache.listFiles();
        for (int i = 0; files != null && i < files.length; i++) {
            File f = files[i];
            if (f.isFile() && f.getName().endsWith(".png") && now - f.lastModified() > DAY && !f.delete()) {
                Log.w(TAG, "pictures: cannot remove " + f);
            }
        }
    }
}
