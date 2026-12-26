package org.pal4.port;

import android.content.Context;
import android.net.Uri;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.text.Normalizer;
import java.util.Locale;

/** Android storage and Unicode adapter for the shared, forward-only PAL4 importer. */
final class UserDataPackage {
    static { System.loadLibrary("pal4_launcher"); }

    interface Progress {
        void update(long done, long total);
        default void publishing(int done, int total) {}
    }

    static final class Result {
        int savedSlots, skippedSlots;
    }

    private UserDataPackage() {}

    private static native byte[] nativeReadinessError(byte[] root) throws IOException;
    private static native int[] nativeInstall(byte[] root, InputStream stream, boolean savesOnly,
                                              boolean importOrOverwrite, Progress progress, byte[] treeStage) throws IOException;

    // JNI takes the PAL4 root for both checks and imports, never its gamedata child.
    static String readinessError(Path root) throws IOException {
        return new String(nativeReadinessError(utf8(root)), StandardCharsets.UTF_8);
    }

    static Result install(Context context, String location, Uri source, boolean wantSaves,
                          Progress progress) throws IOException {
        Path root = GameDataDirectory.root(context, location).toPath();
        InputStream stream = context.getContentResolver().openInputStream(source);
        if (stream == null) throw new IOException("无法打开所选文件");
        return install(root, stream, wantSaves, progress);
    }

    static Result installSaves(Context context, String location, Uri source, boolean overwrite,
                               Progress progress) throws IOException {
        Path root = GameDataDirectory.root(context, location).toPath();
        InputStream stream = context.getContentResolver().openInputStream(source);
        if (stream == null) throw new IOException("无法打开所选文件");
        return installSaves(root, stream, overwrite, progress);
    }

    static Result installSaves(Path root, InputStream stream, boolean overwrite,
                               Progress progress) throws IOException {
        return installStream(root, stream, true, overwrite, progress, null);
    }

    static Result install(Path root, InputStream stream, boolean wantSaves,
                          Progress progress) throws IOException {
        return installStream(root, stream, false, wantSaves, progress, null);
    }

    static Result installSteam(Path root, InputStream stream, Progress progress, Path treeStage) throws IOException {
        return installStream(root, stream, false, false, progress, treeStage);
    }

    private static synchronized Result installStream(Path root, InputStream stream, boolean savesOnly,
                                                     boolean importOrOverwrite, Progress progress, Path treeStage)
            throws IOException {
        try (InputStream input = stream) {
            if (Files.isSymbolicLink(root)) throw new IOException("资源位置不是普通目录");
            int[] counts = nativeInstall(utf8(root), input, savesOnly, importOrOverwrite, progress,
                treeStage == null ? null : utf8(treeStage));
            Result result = new Result();
            result.savedSlots = counts[0];
            result.skippedSlots = counts[1];
            return result;
        }
    }

    private static byte[] utf8(Path path) {
        return path.toAbsolutePath().toString().getBytes(StandardCharsets.UTF_8);
    }

    // JNI uses standard UTF-8 bytes for paths, not Modified UTF-8 strings.
    private static byte[] pathKey(byte[] bytes, boolean fromDisk) {
        String name = new String(bytes, StandardCharsets.UTF_8);
        if (!fromDisk && !Normalizer.isNormalized(name, Normalizer.Form.NFC)) return new byte[0];
        return Normalizer.normalize(name, Normalizer.Form.NFC)
            .toUpperCase(Locale.ROOT).toLowerCase(Locale.ROOT).getBytes(StandardCharsets.UTF_8);
    }

    private static void publish(byte[] staged, byte[] target) throws IOException {
        // Android external storage can be FAT or emulated. Do not request
        // REPLACE_EXISTING, and do not assume support for POSIX hard links.
        Files.move(Paths.get(new String(staged, StandardCharsets.UTF_8)),
                   Paths.get(new String(target, StandardCharsets.UTF_8)));
    }

    private static void fail(byte[] message) throws IOException {
        throw new IOException(new String(message, StandardCharsets.UTF_8));
    }
}
