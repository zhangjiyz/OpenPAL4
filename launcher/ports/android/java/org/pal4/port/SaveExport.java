package org.pal4.port;

import android.Manifest;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.pm.PackageManager;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;

import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.function.IntConsumer;

/** Publish a complete standalone backup in shared Downloads, never in the app's private tree. */
final class SaveExport {
    private SaveExport() {}

    static boolean needsPermission(Context context) {
        return Build.VERSION.SDK_INT < 29 && context.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
            != PackageManager.PERMISSION_GRANTED;
    }

    static String write(Context context, File root, IntConsumer progress) throws IOException {
        SavePackageWriter writer = new SavePackageWriter(root, progress);
        String name = "OpenPAL4-" + new SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.ROOT)
            .format(new Date()) + ".pal4save";
        if (Build.VERSION.SDK_INT >= 29) {
            publish(context.getContentResolver(), name, writer, progress);
        } else {
            publishLegacy(context, name, writer, progress);
        }
        progress.accept(100);
        return name;
    }

    @android.annotation.TargetApi(29)
    private static void publish(ContentResolver resolver, String name, SavePackageWriter writer,
                                IntConsumer progress) throws IOException {
        ContentValues values = new ContentValues();
        values.put(MediaStore.Downloads.DISPLAY_NAME, name);
        values.put(MediaStore.Downloads.MIME_TYPE, "application/octet-stream");
        values.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS);
        values.put(MediaStore.Downloads.IS_PENDING, 1);
        Uri uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
        if (uri == null) throw new IOException("无法在下载目录创建备份");
        boolean published = false;
        try {
            OutputStream out = resolver.openOutputStream(uri, "w");
            if (out == null) throw new IOException("无法写入下载目录");
            writer.write(out, progress);
            values.clear();
            values.put(MediaStore.Downloads.IS_PENDING, 0);
            if (resolver.update(uri, values, null, null) != 1) throw new IOException("无法完成存档导出");
            published = true;
        } finally {
            if (!published) resolver.delete(uri, null, null);
        }
    }

    @SuppressWarnings("deprecation")
    private static void publishLegacy(Context context, String name, SavePackageWriter writer,
                                      IntConsumer progress) throws IOException {
        File dir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
        Files.createDirectories(dir.toPath());
        File target = new File(dir, name);
        File pending = File.createTempFile(".openpal4-", ".tmp", dir);
        try {
            writer.write(Files.newOutputStream(pending.toPath()), progress);
            Files.move(pending.toPath(), target.toPath());
        } finally {
            Files.deleteIfExists(pending.toPath());
        }
        MediaScannerConnection.scanFile(context, new String[]{target.getAbsolutePath()}, null, null);
    }
}
