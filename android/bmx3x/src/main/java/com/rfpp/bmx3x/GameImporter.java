package com.rfpp.bmx3x;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;

import java.io.BufferedInputStream;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Shared storage work for the first-run picker and the SD-card move.
 *
 * The runtime resolves the same root in sdk/runtime/app/main_sdl.cpp: root.txt in the
 * app-specific folder wins, otherwise /storage/emulated/0/<game> is used. Keeping that
 * pointer in sync is what makes a moved folder visible without a rebuild.
 */
final class GameImporter {
    static final String GAME_FOLDER = "BMX3X";
    private static final String PRIMARY = "/storage/emulated/0";

    private GameImporter() {}

    /** The app-specific folder is also where SDL reads root.txt from. */
    static File appFiles(Context c) {
        File f = c.getExternalFilesDir(null);
        return f != null ? f : c.getFilesDir();
    }

    static File rootTxt(Context c) {
        return new File(appFiles(c), "root.txt");
    }

    /** The folder the native side will use on its next launch. */
    static File currentRoot(Context c) {
        File pointer = rootTxt(c);
        if (pointer.isFile()) {
            try (BufferedReader r = new BufferedReader(new FileReader(pointer))) {
                String line = r.readLine();
                if (line != null && !line.trim().isEmpty()) {
                    File p = new File(line.trim());
                    if (!p.isAbsolute()) p = new File(appFiles(c), p.getPath());
                    if (p.isDirectory()) return p;
                }
            } catch (IOException ignored) {
                // A broken pointer falls through to the primary folder.
            }
        }
        return new File(PRIMARY, GAME_FOLDER);
    }

    static void writeRoot(Context c, File root) throws IOException {
        File pointer = rootTxt(c);
        File parent = pointer.getParentFile();
        if (parent != null && !parent.isDirectory()) parent.mkdirs();
        try (Writer w = new java.io.OutputStreamWriter(new FileOutputStream(pointer), StandardCharsets.UTF_8)) {
            w.write(root.getAbsolutePath());
            w.write('\n');
        }
    }

    static void clearRoot(Context c) {
        rootTxt(c).delete();
    }

    /** Case-insensitive, mirroring FindAssets()/FindXbe() in the runtime. */
    static boolean hasGameData(File root) {
        if (root == null || !root.isDirectory()) return false;
        File[] entries = root.listFiles();
        if (entries == null) return false;
        for (File e : entries) {
            String n = e.getName();
            if (e.isDirectory() && n.equalsIgnoreCase("assets")) {
                File[] inner = e.listFiles();
                if (inner != null)
                    for (File f : inner)
                        if (f.isFile() && isGameFile(f.getName())) return true;
            }
            if (e.isFile() && isGameFile(n)) return true;
            if (e.isDirectory() && (n.equalsIgnoreCase("DATA") || n.equalsIgnoreCase("movies"))) return true;
        }
        return false;
    }

    private static boolean isGameFile(String name) {
        return name.equalsIgnoreCase("default.xbe") || name.toLowerCase(Locale.ROOT).endsWith(".iso");
    }

    /** Removable volumes, derived from the app's own directory on each card. */
    static List<File> sdRoots(Context c) {
        List<File> out = new ArrayList<>();
        File[] dirs = c.getExternalFilesDirs(null);
        String suffix = File.separator + "Android" + File.separator + "data" + File.separator +
                        c.getPackageName() + File.separator + "files";
        for (File d : dirs) {
            if (d == null) continue;
            String path = d.getAbsolutePath();
            if (!path.endsWith(suffix)) continue;
            String root = path.substring(0, path.length() - suffix.length());
            if (root.isEmpty() || root.equals(PRIMARY)) continue;
            File f = new File(root);
            if (!out.contains(f)) out.add(f);
        }
        return out;
    }

    static String displayName(Context c, Uri uri) {
        try {
            Cursor cursor = c.getContentResolver().query(
                    uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null);
            if (cursor != null) {
                try {
                    int idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                    if (idx >= 0 && cursor.moveToFirst()) {
                        String n = cursor.getString(idx);
                        if (n != null && !n.isEmpty()) return n;
                    }
                } finally {
                    cursor.close();
                }
            }
        } catch (Exception ignored) {
            // Fall through to the URI's last segment.
        }
        String last = uri.getLastPathSegment();
        if (last == null || last.isEmpty()) return "game.iso";
        int slash = last.lastIndexOf('/');
        return slash >= 0 ? last.substring(slash + 1) : last;
    }

    /** Import either a disc image or a ZIP of an already-extracted game. Returns true when
     *  the source was actually removed (only meaningful when {@code move} was requested). */
    static boolean importFile(Context c, Uri uri, String name, boolean move, File root) throws IOException {
        String lower = name.toLowerCase(Locale.ROOT);
        if (!lower.endsWith(".iso") && !lower.endsWith(".zip"))
            throw new IOException("Pilih file .iso atau .zip (file game).");

        if (!root.isDirectory() && !root.mkdirs())
            throw new IOException("Gagal membuat folder " + root.getAbsolutePath());

        if (lower.endsWith(".iso")) {
            File assets = new File(root, "Assets");
            if (!assets.isDirectory() && !assets.mkdirs())
                throw new IOException("Gagal membuat folder " + assets.getAbsolutePath());
            File dest = new File(assets, safeFileName(name));
            try (InputStream in = c.getContentResolver().openInputStream(uri)) {
                if (in == null) throw new IOException("File tidak bisa dibaca.");
                try (OutputStream out = new FileOutputStream(dest)) {
                    copy(in, out);
                }
            }
        } else {
            extractZip(c, uri, root);
        }

        return move && deleteSource(c, uri);
    }

    private static String safeFileName(String name) {
        String n = name.replace('\\', '/');
        int slash = n.lastIndexOf('/');
        if (slash >= 0) n = n.substring(slash + 1);
        n = n.replace("..", "_").replace(":", "_");
        if (n.isEmpty() || n.equals(".")) n = "game.iso";
        if (!n.toLowerCase(Locale.ROOT).endsWith(".iso")) n += ".iso";
        return n;
    }

    /**
     * Zip-slip safe entry name. A leading game folder is dropped so the archive lands as
     * <root>/Assets/... whether it was zipped as "BMX3X/Assets/..." or just "Assets/...".
     */
    private static String zipPath(String raw) {
        String s = raw.replace('\\', '/');
        while (s.startsWith("/")) s = s.substring(1);
        List<String> parts = new ArrayList<>();
        for (String p : s.split("/")) {
            if (p.isEmpty() || p.equals(".")) continue;
            if (p.equals("..") || p.indexOf(':') >= 0) return null;
            parts.add(p);
        }
        if (parts.isEmpty()) return null;
        String first = parts.get(0).toLowerCase(Locale.ROOT);
        boolean known = first.equals("assets") || first.equals("data") || first.equals("movies") ||
                        first.equals("default.xbe");
        if (!known && parts.size() > 1) parts.remove(0);
        return String.join("/", parts);
    }

    private static void extractZip(Context c, Uri uri, File root) throws IOException {
        try (InputStream raw = c.getContentResolver().openInputStream(uri)) {
            if (raw == null) throw new IOException("File tidak bisa dibaca.");
            try (ZipInputStream zis = new ZipInputStream(new BufferedInputStream(raw))) {
                byte[] buf = new byte[1 << 16];
                ZipEntry e;
                while ((e = zis.getNextEntry()) != null) {
                    if (e.isDirectory()) continue;
                    String rel = zipPath(e.getName());
                    if (rel == null) continue;
                    File dest = new File(root, rel);
                    File parent = dest.getParentFile();
                    if (parent != null && !parent.isDirectory() && !parent.mkdirs())
                        throw new IOException("Gagal membuat folder " + parent.getAbsolutePath());
                    try (OutputStream out = new FileOutputStream(dest)) {
                        int n;
                        while ((n = zis.read(buf)) > 0) out.write(buf, 0, n);
                    }
                    zis.closeEntry();
                }
            }
        }
    }

    private static boolean deleteSource(Context c, Uri uri) {
        try {
            if ("content".equals(uri.getScheme()) && DocumentsContract.isDocumentUri(c, uri))
                DocumentsContract.deleteDocument(c.getContentResolver(), uri);
            else
                c.getContentResolver().delete(uri, null, null);
            return true;
        } catch (Exception ignored) {
            // Some providers do not grant delete on an OPEN_DOCUMENT URI. The game is already
            // in place, so report the stale source instead of failing the whole import.
            return false;
        }
    }

    private static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] buf = new byte[1 << 16];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
    }

    /** Copy first, delete only after the copy succeeded; never lose a game to a partial move. */
    static void moveTree(File from, File to) throws IOException {
        if (from == null || !from.isDirectory())
            throw new IOException("Folder game tidak ditemukan.");
        if (from.getAbsolutePath().equals(to.getAbsolutePath())) return;
        copyTree(from, to);
        deleteTree(from);
    }

    private static void copyTree(File from, File to) throws IOException {
        if (!to.isDirectory() && !to.mkdirs())
            throw new IOException("Gagal membuat folder " + to.getAbsolutePath());
        File[] entries = from.listFiles();
        if (entries == null) throw new IOException("Gagal membaca " + from.getAbsolutePath());
        for (File e : entries) {
            File dest = new File(to, e.getName());
            if (e.isDirectory()) {
                copyTree(e, dest);
            } else if (e.isFile()) {
                try (InputStream in = new FileInputStream(e); OutputStream out = new FileOutputStream(dest)) {
                    copy(in, out);
                }
            }
        }
    }

    private static void deleteTree(File dir) {
        File[] entries = dir.listFiles();
        if (entries != null)
            for (File e : entries) {
                if (e.isDirectory()) deleteTree(e);
                else e.delete();
            }
        dir.delete();
    }
}
