package org.pal4.port;

import android.content.Context;
import android.content.IntentSender;
import android.content.pm.PackageInstaller;
import android.os.Build;
import android.os.SystemClock;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.function.IntConsumer;

import javax.net.ssl.HttpsURLConnection;

final class AndroidUpdateClient {
    private static final String ORIGIN = "https://gitee.com/";
    private static final String INDEX_PATH = BuildConfig.UPDATE_INDEX_PATH;
    private static final String HISTORY_PATH = "/raw/main/launcher/versions/android-notes.txt";
    private static final String SEGMENT = "[A-Za-z0-9_-][A-Za-z0-9._-]{0,99}";
    private static final int MAX_INDEX_BYTES = 4096;
    private static final class NativeManifest {
        static { System.loadLibrary("pal4_launcher"); }
        static native byte[][] parse(byte[] json) throws IOException;
    }

    static final class UpdateInfo {
        final int versionCode;
        final String versionName;
        final String fileName;
        final long size;
        final String sha256;
        final String releaseNotes;
        final String coreVersion;
        private final String repository;
        private final URL downloadUrl;

        private UpdateInfo(int versionCode, String versionName, String fileName, long size, String sha256,
                           String repository, URL downloadUrl, String releaseNotes, String coreVersion) {
            this.versionCode = versionCode;
            this.versionName = versionName;
            this.fileName = fileName;
            this.size = size;
            this.sha256 = sha256;
            this.releaseNotes = releaseNotes;
            this.coreVersion = coreVersion;
            this.repository = repository;
            this.downloadUrl = downloadUrl;
        }

        boolean isNewerThan(int installedVersionCode) {
            return versionCode > installedVersionCode;
        }
    }

    private AndroidUpdateClient() {}

    static UpdateInfo check() throws IOException {
        String repo = BuildConfig.GITEE_RELEASE_REPO;
        UpdateInfo update = parseIndex(repo, text(openIndex(indexUrl(repo)), MAX_INDEX_BYTES));
        String notes = AndroidUpdateNotes.forUpgrade(BuildConfig.VERSION_CODE, update.versionCode,
            update.versionName, update.releaseNotes, () ->
                text(openIndex(new URL(ORIGIN + repo + HISTORY_PATH)), 512 * 1024));
        return new UpdateInfo(update.versionCode, update.versionName, update.fileName, update.size,
            update.sha256, repo, update.downloadUrl, notes, update.coreVersion);
    }

    static URL indexUrl(String repo) throws IOException {
        if (!repo.matches(SEGMENT + "/" + SEGMENT)) {
            throw new IOException("尚未配置 Gitee 发行版仓库，此版本不检查在线更新。");
        }
        return new URL(ORIGIN + repo + INDEX_PATH);
    }

    static UpdateInfo parseIndex(String repo, String json) throws IOException {
        if (!repo.matches(SEGMENT + "/" + SEGMENT)) throw new IOException("无效的 Gitee 仓库。");
        byte[] bytes = json.getBytes(StandardCharsets.UTF_8);
        if (bytes.length > MAX_INDEX_BYTES) throw new IOException("更新清单过大。");
        try {
            byte[][] fields = NativeManifest.parse(bytes);
            if (fields == null || fields.length != 8) throw new IOException("更新清单解析结果无效。");
            String[] value = new String[fields.length];
            for (int i = 0; i < fields.length; ++i) value[i] = new String(fields[i], StandardCharsets.UTF_8);
            URL apk = new URL(ORIGIN + repo + "/releases/download/" + value[4] + "/" + value[2]);
            return new UpdateInfo(Integer.parseInt(value[0]), value[1], value[2], Long.parseLong(value[3]),
                                  value[5], repo, apk, value[6], value[7]);
        } catch (LinkageError | NumberFormatException error) {
            throw new IOException("无法加载安卓更新清单校验器。", error);
        }
    }

    private static HttpsURLConnection openIndex(URL initial) throws IOException {
        URL url = initial;
        for (int redirects = 0; redirects <= 3; ++redirects) {
            HttpsURLConnection connection = connect(url);
            if (initial.getPath().endsWith(HISTORY_PATH)) {
                connection.setConnectTimeout(3000);
                connection.setReadTimeout(4000);
            }
            boolean handover = false;
            try {
                int status = connection.getResponseCode();
                if (status == 200) { handover = true; return connection; }
                if (redirects < 3 && (status == 301 || status == 302 || status == 303 ||
                                      status == 307 || status == 308)) {
                    String location = connection.getHeaderField("Location");
                    if (location == null) throw new IOException("更新清单重定向缺少目标。");
                    URL next = new URL(url, location);
                    if (!trustedRawRedirect(next, initial.getPath())) {
                        throw new IOException("更新清单重定向到不受信任的地址。");
                    }
                    url = next;
                    continue;
                }
                throw new IOException("更新清单请求失败（HTTP " + status + "）。");
            } finally {
                if (!handover) connection.disconnect();
            }
        }
        throw new IOException("更新清单重定向次数过多。");
    }

    static boolean trustedIndexRedirect(URL url, String repo) {
        return trustedRawRedirect(url, "/" + repo + INDEX_PATH);
    }

    private static boolean trustedRawRedirect(URL url, String expectedPath) {
        return "https".equals(url.getProtocol()) && url.getUserInfo() == null &&
            url.getRef() == null && (url.getPort() == -1 || url.getPort() == 443) &&
            "raw.giteeusercontent.com".equalsIgnoreCase(url.getHost()) &&
            expectedPath.equals(url.getPath());
    }

    private static String text(HttpsURLConnection connection, int maxBytes) throws IOException {
        try (InputStream input = response(connection, maxBytes);
             ByteArrayOutputStream bytes = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            for (int count; (count = input.read(buffer)) != -1; ) {
                if (bytes.size() + count > maxBytes) throw new IOException("Gitee 更新元数据过大。");
                bytes.write(buffer, 0, count);
            }
            return new String(bytes.toByteArray(), StandardCharsets.UTF_8);
        } finally {
            connection.disconnect();
        }
    }

    static int download(Context context, UpdateInfo update, IntConsumer progress) throws IOException {
        PackageInstaller installer = context.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams params =
            new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(context.getPackageName());
        params.setSize(update.size);
        if (Build.VERSION.SDK_INT >= 31) {
            params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED);
        }

        MessageDigest digest = sha256();
        int sessionId = installer.createSession(params);
        boolean verified = false;
        try {
            HttpsURLConnection connection = open(update.downloadUrl, update.repository, update.fileName);
            try (InputStream input = response(connection, update.size);
                 PackageInstaller.Session session = installer.openSession(sessionId);
                 OutputStream output = session.openWrite("base.apk", 0, update.size)) {
                byte[] buffer = new byte[128 * 1024];
                long written = 0;
                long lastProgress = SystemClock.elapsedRealtime();
                for (int count; (count = input.read(buffer)) != -1; ) {
                    if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                    written += count;
                    if (written > update.size) throw new IOException("更新包大小与清单不符。");
                    output.write(buffer, 0, count);
                    digest.update(buffer, 0, count);
                    long now = SystemClock.elapsedRealtime();
                    if (now - lastProgress >= 150) {
                        progress.accept((int) Math.min(99, written * 100 / update.size));
                        lastProgress = now;
                    }
                }
                if (written != update.size) throw new IOException("更新包下载不完整。");
                if (!update.sha256.equalsIgnoreCase(hex(digest.digest()))) {
                    throw new IOException("更新包 SHA-256 校验失败。");
                }
                session.fsync(output);
            } finally {
                connection.disconnect();
            }
            progress.accept(100);
            verified = true;
            return sessionId;
        } finally {
            if (!verified) abandon(context, sessionId);
        }
    }

    static void commit(Context context, int sessionId, IntentSender callback) throws IOException {
        try (PackageInstaller.Session session =
                 context.getPackageManager().getPackageInstaller().openSession(sessionId)) {
            session.commit(callback);
        }
    }

    static void abandon(Context context, int sessionId) {
        try {
            context.getPackageManager().getPackageInstaller().abandonSession(sessionId);
        } catch (RuntimeException error) {
            Log.d("PAL4", "Update session already closed: " + sessionId, error);
        }
    }

    private static HttpsURLConnection open(URL initial, String repo, String name) throws IOException {
        URL url = initial;
        for (int redirects = 0; redirects <= 3; ++redirects) {
            HttpsURLConnection connection = connect(url);
            boolean handover = false;
            try {
                int status = connection.getResponseCode();
                if (status == 200) {
                    handover = true;
                    return connection;
                }
                if (redirects < 3 && (status == 301 || status == 302 ||
                    status == 303 || status == 307 || status == 308)) {
                    String location = connection.getHeaderField("Location");
                    if (location == null) throw new IOException("Gitee 附件重定向缺少目标。");
                    URL next = new URL(url, location);
                    if (!trustedAttachmentRedirect(next, repo, name)) {
                        throw new IOException("Gitee 附件重定向到不受信任的地址。");
                    }
                    url = next;
                    continue;
                }
                throw new IOException("更新包请求失败（HTTP " + status + "）。");
            } finally {
                if (!handover) connection.disconnect();
            }
        }
        throw new IOException("Gitee 附件重定向次数过多。");
    }

    // Public Release assets redirect through the repo's attachment endpoint
    // and then Gitee's own foruda CDN. Never follow off-platform URLs.
    static boolean trustedAttachmentRedirect(URL url, String repo, String name) {
        if (!"https".equals(url.getProtocol()) || url.getUserInfo() != null ||
            url.getRef() != null || (url.getPort() != -1 && url.getPort() != 443)) return false;
        String path = url.getPath();
        if ("gitee.com".equalsIgnoreCase(url.getHost())) {
            return url.getQuery() == null && path.matches(java.util.regex.Pattern.quote("/" + repo +
                "/attach_files/") + "[0-9]+/download/" + java.util.regex.Pattern.quote(name));
        }
        return "foruda.gitee.com".equalsIgnoreCase(url.getHost()) &&
            // Foruda may lowercase the filename. Keep the host and numeric path exact.
            path.matches("/attach_file/[0-9]+/(?i:" + java.util.regex.Pattern.quote(name) + ")");
    }

    private static HttpsURLConnection connect(URL url) throws IOException {
        HttpsURLConnection connection = (HttpsURLConnection) url.openConnection();
        connection.setConnectTimeout(10000);
        connection.setReadTimeout(30000);
        connection.setInstanceFollowRedirects(false);
        connection.setUseCaches(false);
        connection.setRequestProperty("Accept-Encoding", "identity");
        return connection;
    }

    private static InputStream response(HttpsURLConnection connection, long maxSize) throws IOException {
        int status = connection.getResponseCode();
        if (status != 200) throw new IOException("更新服务器返回 HTTP " + status + "。");
        if (connection.getContentLengthLong() > maxSize) throw new IOException("更新文件大小超出清单限制。");
        return connection.getInputStream();
    }

    private static MessageDigest sha256() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException error) {
            throw new AssertionError(error);
        }
    }

    private static String hex(byte[] bytes) {
        StringBuilder result = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) {
            result.append(Character.forDigit((value & 0xff) >>> 4, 16));
            result.append(Character.forDigit(value & 0xf, 16));
        }
        return result.toString();
    }
}
