package org.pal4.port;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.AssetManager;
import android.util.Log;

import java.io.BufferedReader;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.nio.channels.Channels;
import java.nio.channels.FileChannel;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.security.DigestInputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

final class BundledGameData {
    private static final String ASSET_ROOT = "pal4-offline/";
    private static final String INDEX = ASSET_ROOT + "index.tsv";
    private static final String HEADER = "OPENPAL4-OFFLINE-1";
    private static final String RECEIPTS = "offline_game_data_receipts";
    private static final int BUFFER_BYTES = 256 * 1024;

    interface Progress {
        void update(long installed, long total);
    }

    private static final class Entry {
        final String path;
        final long size;
        final String hash;

        Entry(String path, long size, String hash) {
            this.path = path;
            this.size = size;
            this.hash = hash;
        }
    }

    private static final class Manifest {
        final List<Entry> entries = new ArrayList<>();
        long total;
        String fingerprint;
    }

    private BundledGameData() {}

    static boolean hasBundle(Context context) {
        try (InputStream index = context.getAssets().open(INDEX)) {
            return true;
        } catch (IOException absent) {
            return false;
        }
    }

    static boolean install(Context context, String storage, Progress progress) throws IOException {
        final AssetManager assets = context.getAssets();
        final InputStream index;
        try {
            index = assets.open(INDEX);
        } catch (FileNotFoundException absent) {
            return false;
        }
        final Manifest manifest = readManifest(index);
        final Path root = GameDataDirectory.open(context, storage).getParentFile().getCanonicalFile().toPath();
        final SharedPreferences receipts = context.getSharedPreferences(RECEIPTS, Context.MODE_PRIVATE);
        final String protectedKey = root + ":protected";
        if (manifest.fingerprint.equals(receipts.getString(root.toString(), null)) &&
            hasInstalledFiles(root, manifest, receipts.getStringSet(protectedKey, Collections.emptySet()))) {
            progress.update(manifest.total, manifest.total);
            return true;
        }
        if (!receipts.edit().remove(root.toString()).remove(protectedKey).commit())
            throw new IOException("无法更新离线安装回执。");

        final Path stage = root.resolve(".openpal4-offline-stage");
        if (Files.isSymbolicLink(stage)) throw new IOException("离线安装暂存目录无效。");
        Files.createDirectories(stage);
        final Path pending = stage.resolve("pending");
        Files.deleteIfExists(pending);
        final byte[] buffer = new byte[BUFFER_BYTES];
        final Set<String> protectedFiles = new HashSet<>();
        long completed = 0;
        progress.update(completed, manifest.total);
        for (Entry entry : manifest.entries) {
            checkInterrupted();
            final Path target = resolveTarget(root, entry.path);
            if (Files.exists(target, LinkOption.NOFOLLOW_LINKS)) {
                if (!Files.isRegularFile(target, LinkOption.NOFOLLOW_LINKS))
                    throw new IOException("已有路径不是可用的资源文件：" + entry.path);
                if (Files.size(target) != entry.size || !hashFile(target, entry, buffer,
                        completed, manifest.total, progress).equals(entry.hash)) {
                    Log.w("PAL4", "Offline install preserved existing file: " + entry.path);
                    protectedFiles.add(entry.path);
                }
            } else {
                Files.createDirectories(target.getParent());
                copyAsset(assets, entry, pending, target, buffer, completed, manifest.total, progress);
            }
            completed += entry.size;
            progress.update(completed, manifest.total);
        }
        if (!receipts.edit().putString(root.toString(), manifest.fingerprint)
            .putStringSet(protectedKey, protectedFiles).commit())
            throw new IOException("资源已安装，但无法保存离线安装回执。");
        return true;
    }

    private static Manifest readManifest(InputStream input) throws IOException {
        final Manifest manifest = new Manifest();
        final MessageDigest digest = sha256();
        final Set<String> paths = new HashSet<>();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
            new DigestInputStream(input, digest), StandardCharsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT)))) {
            if (!HEADER.equals(reader.readLine())) throw new IOException("离线安装清单版本无效。");
            for (String line; (line = reader.readLine()) != null; ) {
                checkInterrupted();
                final String[] fields = line.split("\t", -1);
                if (fields.length != 3 || !fields[0].matches("[0-9]{1,19}") ||
                    !fields[1].matches("[0-9a-f]{64}") || !validPath(fields[2]) ||
                    !paths.add(fields[2])) {
                    throw new IOException("离线安装清单含有无效或重复条目。");
                }
                final long size;
                try {
                    size = Long.parseLong(fields[0]);
                    manifest.total = Math.addExact(manifest.total, size);
                } catch (ArithmeticException | NumberFormatException error) {
                    throw new IOException("离线安装清单中的资源大小无效。", error);
                }
                manifest.entries.add(new Entry(fields[2], size, fields[1]));
            }
        }
        if (manifest.entries.isEmpty()) throw new IOException("离线安装清单为空。");
        manifest.fingerprint = hex(digest.digest());
        return manifest;
    }

    private static boolean validPath(String path) {
        if (!(path.startsWith("gamedata/") || path.startsWith("mods/openpal4/gamedatas/ui/")) ||
            path.indexOf('\\') >= 0 || path.indexOf(':') >= 0 || path.length() > 1024) return false;
        for (int i = 0; i < path.length(); ++i)
            if (Character.isISOControl(path.charAt(i))) return false;
        for (String part : path.split("/", -1))
            if (part.isEmpty() || ".".equals(part) || "..".equals(part)) return false;
        return true;
    }

    private static Path resolveTarget(Path root, String path) throws IOException {
        Path target = root;
        for (String segment : path.split("/")) {
            target = target.resolve(segment);
            if (Files.isSymbolicLink(target))
                throw new IOException("离线安装目录含有符号链接：" + path);
        }
        return target;
    }

    private static boolean hasInstalledFiles(Path root, Manifest manifest, Set<String> protectedFiles) throws IOException {
        for (Entry entry : manifest.entries) {
            checkInterrupted();
            final Path target = resolveTarget(root, entry.path);
            if (!Files.isRegularFile(target, LinkOption.NOFOLLOW_LINKS) ||
                (!protectedFiles.contains(entry.path) && Files.size(target) != entry.size))
                return false;
        }
        return true;
    }

    private static String hashFile(Path path, Entry entry, byte[] buffer, long completed,
                                   long total, Progress progress) throws IOException {
        try (InputStream input = Files.newInputStream(path)) {
            return stream(input, null, entry, buffer, completed, total, progress);
        }
    }

    private static void copyAsset(AssetManager assets, Entry entry, Path pending, Path target,
                                  byte[] buffer, long completed, long total, Progress progress) throws IOException {
        try {
            try (InputStream input = assets.open(ASSET_ROOT + "payload/" + entry.path, AssetManager.ACCESS_STREAMING);
                 FileChannel output = FileChannel.open(pending, StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE)) {
                final String hash = stream(input, Channels.newOutputStream(output), entry,
                    buffer, completed, total, progress);
                if (!entry.hash.equals(hash)) throw new IOException("资源校验失败：" + entry.path);
                output.force(true);
            }
            checkInterrupted();
            // Both paths are on the selected PAL4 volume. Omit REPLACE_EXISTING
            // so a file already present at the destination is preserved.
            Files.move(pending, target);
        } finally {
            Files.deleteIfExists(pending);
        }
    }

    private static String stream(InputStream input, OutputStream output, Entry entry, byte[] buffer,
                                 long completed, long total, Progress progress) throws IOException {
        final MessageDigest digest = sha256();
        long bytes = 0;
        for (int count; (count = input.read(buffer)) != -1; ) {
            checkInterrupted();
            if (count > entry.size - bytes) throw new IOException("资源大小与清单不符：" + entry.path);
            if (output != null) output.write(buffer, 0, count);
            digest.update(buffer, 0, count);
            bytes += count;
            progress.update(completed + bytes, total);
        }
        if (bytes != entry.size) throw new IOException("资源大小与清单不符：" + entry.path);
        return hex(digest.digest());
    }

    private static void checkInterrupted() throws InterruptedIOException {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException("离线安装已暂停。");
    }

    private static MessageDigest sha256() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException error) {
            throw new AssertionError(error);
        }
    }

    private static String hex(byte[] bytes) {
        final char[] digits = "0123456789abcdef".toCharArray();
        final char[] text = new char[2 * bytes.length];
        for (int i = 0; i < bytes.length; ++i) {
            text[2 * i] = digits[(bytes[i] & 0xff) >>> 4];
            text[2 * i + 1] = digits[bytes[i] & 0x0f];
        }
        return new String(text);
    }
}
