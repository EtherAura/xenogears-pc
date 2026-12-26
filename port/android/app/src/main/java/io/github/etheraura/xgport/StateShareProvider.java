// Private read-only ContentProvider for sharing scrubbed save states (xg-htn.60.20.4).
// Serves staged files ONLY from getCacheDir()/shared-states/ via 128-bit random tokens.
// Never constructs a File from uri.getPath() (zero path traversal).
package io.github.etheraura.xgport;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.security.SecureRandom;
import java.util.concurrent.ConcurrentHashMap;

public class StateShareProvider extends ContentProvider {
    private static final SecureRandom RNG = new SecureRandom();
    private static final ConcurrentHashMap<String, Entry> TOKENS = new ConcurrentHashMap<>();

    private static final class Entry {
        final File file;
        final String displayName;

        Entry(File file, String displayName) {
            this.file = file;
            this.displayName = displayName;
        }
    }

    /** Registers a staged file inside cacheDir/shared-states/ under a fresh 128-bit hex token. */
    static Uri register(Context ctx, File stagedFile, String displayName) throws IOException {
        File root = new File(ctx.getCacheDir(), "shared-states").getCanonicalFile();
        File canon = stagedFile.getCanonicalFile();
        String rootPath = root.getPath() + File.separator;
        if (!canon.getPath().startsWith(rootPath) || !canon.isFile()) {
            throw new SecurityException("staged save state is outside shared-states cache");
        }
        String safeName = sanitizeDisplayName(displayName);
        byte[] raw = new byte[16];
        RNG.nextBytes(raw);
        StringBuilder hex = new StringBuilder(32);
        for (byte b : raw) {
            hex.append(String.format("%02x", b & 0xFF));
        }
        String token = hex.toString();
        TOKENS.clear(); // keep only the active share registered
        TOKENS.put(token, new Entry(canon, safeName));
        return new Uri.Builder()
                .scheme("content")
                .authority(ctx.getPackageName() + ".stateshare")
                .appendPath(token)
                .build();
    }

    static void clearTokens() {
        TOKENS.clear();
    }

    private static String sanitizeDisplayName(String name) {
        if (name == null || name.isEmpty()) return "Xenogears.xgs";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < name.length() && sb.length() < 100; i++) {
            char c = name.charAt(i);
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                    || c == ' ' || c == '-' || c == '_' || c == '.' || c == ',') {
                sb.append(c);
            }
        }
        String out = sb.toString().trim();
        if (out.isEmpty() || out.startsWith(".")) return "Xenogears.xgs";
        if (!out.endsWith(".xgs")) out = out + ".xgs";
        return out;
    }

    private static Entry lookup(Uri uri) {
        if (uri == null) return null;
        java.util.List<String> segs = uri.getPathSegments();
        if (segs == null || segs.size() != 1) return null;
        String token = segs.get(0);
        if (token == null || token.length() != 32) return null;
        for (int i = 0; i < 32; i++) {
            char c = token.charAt(i);
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return null;
        }
        return TOKENS.get(token);
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public String getType(Uri uri) {
        return lookup(uri) != null ? "application/octet-stream" : null;
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        Entry e = lookup(uri);
        if (e == null || !e.file.isFile()) return null;
        String[] cols = (projection != null && projection.length > 0)
                ? projection
                : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        MatrixCursor cursor = new MatrixCursor(cols, 1);
        Object[] row = new Object[cols.length];
        for (int i = 0; i < cols.length; i++) {
            if (OpenableColumns.DISPLAY_NAME.equals(cols[i])) {
                row[i] = e.displayName;
            } else if (OpenableColumns.SIZE.equals(cols[i])) {
                row[i] = e.file.length();
            }
        }
        cursor.addRow(row);
        return cursor;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new SecurityException("StateShareProvider is read-only");
        }
        Entry e = lookup(uri);
        if (e == null || !e.file.isFile()) {
            throw new FileNotFoundException("unknown or expired shared save state");
        }
        return ParcelFileDescriptor.open(e.file, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException("StateShareProvider is read-only");
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("StateShareProvider is read-only");
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("StateShareProvider is read-only");
    }
}
