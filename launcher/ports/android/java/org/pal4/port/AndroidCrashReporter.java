package org.pal4.port;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.util.AtomicFile;
import android.util.Base64;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

import javax.net.ssl.HttpsURLConnection;

final class AndroidCrashReporter {
    private static final String REPORT_URL =
        "https://pal4.pal4funs.top/openpal4/android/vk/crash-report";
    private static final String TAG = "PAL4Crash";
    private static final String GAME_MARKER = "OpenPAL4/";
    private static final String LAST_SENT = "last_sent_crash_time";
    private static final int MAX_REPORT = 2 * 1024 * 1024;
    private static final int MAX_TRACE = 1024 * 1024;
    private static final int MAX_LOG = 48 * 1024;
    private static final int MAX_STATUS = 8 * 1024;

    private AndroidCrashReporter() {}

    static void markGameStart(Context context) {
        if (Build.VERSION.SDK_INT < 30) return;
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        if (manager == null) return;
        byte[] marker = (GAME_MARKER + BuildConfig.VERSION_CODE + "/" + BuildConfig.VERSION_NAME)
            .getBytes(StandardCharsets.UTF_8);
        if (marker.length > 128) return;
        try {
            manager.setProcessStateSummary(marker);
        } catch (RuntimeException error) {
            Log.w(TAG, "Unable to record the running game version", error);
        }
    }

    static synchronized boolean prepare(Context context) throws IOException {
        AtomicFile pending = pendingFile(context);
        long lastSent = settings(context).getLong(LAST_SENT, 0);
        byte[] existing = readPending(pending);
        if (existing != null) {
            if (longField(existing, "crashTimeMs") > lastSent) return true;
            pending.delete();
        }

        File logs = new File(context.getFilesDir(), "vulkan-logs");
        File runtimeFile = new File(logs, "runtime.log");
        long logTime = runtimeFile.lastModified();
        String runtime = tail(runtimeFile, MAX_LOG);
        String runtimeError = logTime > lastSent ? firstFailure(runtime) : null;
        ApplicationExitInfo exit = Build.VERSION.SDK_INT >= 30 ? findExit(context, lastSent) : null;
        if (runtimeError == null && exit == null) return false;
        // Prefer the OS record when it describes the same failure as the log.
        boolean fromExit = exit != null && (runtimeError == null || exit.getTimestamp() >= logTime);
        long crashTime = fromExit ? exit.getTimestamp() : logTime;
        try {
            JSONObject report = new JSONObject();
            report.put("schema", 1);
            report.put("packageName", context.getPackageName());
            report.put("reportId", UUID.randomUUID().toString().replace("-", ""));
            report.put("observedVersionCode", BuildConfig.VERSION_CODE);
            report.put("observedVersionName", BuildConfig.VERSION_NAME);
            report.put("crashTimeMs", crashTime);
            report.put("apiLevel", Build.VERSION.SDK_INT);
            report.put("deviceModel", CrashDeviceModel.format(Build.BRAND, Build.MODEL));
            JSONArray abis = new JSONArray();
            for (String abi : Build.SUPPORTED_ABIS) abis.put(abi);
            report.put("abis", abis);
            if (fromExit) {
                addExit(report, exit);
            } else {
                report.put("reason", "process");
                report.put("description", limitedDescription(runtimeError));
            }
            // A new play session may already have replaced these files.
            if (!runtime.isEmpty() && logTime <= crashTime) report.put("runtimeLog", runtime);
            File scene = new File(logs, "status.json");
            if (scene.isFile() && scene.lastModified() <= crashTime) {
                report.put("sceneStatus", tail(scene, MAX_STATUS));
            }
            writePending(pending, report.toString().getBytes(StandardCharsets.UTF_8));
            return true;
        } catch (JSONException error) {
            throw new IOException("无法生成崩溃报告。", error);
        }
    }

    static synchronized String upload(Context context) throws IOException {
        AtomicFile pending = pendingFile(context);
        byte[] report = readPending(pending);
        if (report == null) throw new IOException("没有待上传的崩溃报告。");
        String id = stringField(report, "reportId");
        long crashTime = longField(report, "crashTimeMs");
        HttpsURLConnection connection = (HttpsURLConnection) new URL(REPORT_URL).openConnection();
        connection.setRequestMethod("POST");
        connection.setRequestProperty("Content-Type", "application/json");
        connection.setRequestProperty("Accept", "application/json");
        connection.setConnectTimeout(10000);
        connection.setReadTimeout(20000);
        connection.setInstanceFollowRedirects(false);
        connection.setDoOutput(true);
        connection.setFixedLengthStreamingMode(report.length);
        try {
            try (OutputStream output = connection.getOutputStream()) {
                output.write(report);
            }
            int status = connection.getResponseCode();
            if (status != 200 && status != 201) {
                throw new IOException("报告服务器返回 HTTP " + status + "。");
            }
            try (InputStream input = connection.getInputStream()) {
                byte[] receipt = readBounded(input, 4096);
                if (receipt.length > 4096 || !id.equals(stringField(receipt, "reportId"))) {
                    throw new IOException("服务器回执与报告不符。");
                }
            }
            if (!settings(context).edit().putLong(LAST_SENT, crashTime).commit()) {
                throw new IOException("报告已收到，但本机未保存回执。");
            }
            pending.delete();
            return id;
        } finally {
            connection.disconnect();
        }
    }

    @android.annotation.TargetApi(30)
    private static ApplicationExitInfo findExit(Context context, long lastSent) {
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        if (manager == null) return null;
        ApplicationExitInfo latest = null;
        try {
            for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(
                    context.getPackageName(), 0, 16)) {
                if (!context.getPackageName().equals(exit.getProcessName()) ||
                    exit.getTimestamp() <= lastSent) continue;
                int reason = exit.getReason();
                if (reason == ApplicationExitInfo.REASON_CRASH ||
                    reason == ApplicationExitInfo.REASON_CRASH_NATIVE) {
                    if (latest == null || exit.getTimestamp() > latest.getTimestamp()) latest = exit;
                }
            }
        } catch (RuntimeException error) {
            Log.w(TAG, "Unable to read Android process exit history", error);
        }
        return latest;
    }

    @android.annotation.TargetApi(30)
    private static void addExit(JSONObject report, ApplicationExitInfo exit) throws JSONException {
        boolean nativeCrash = exit.getReason() == ApplicationExitInfo.REASON_CRASH_NATIVE;
        report.put("reason", nativeCrash ? "native" : "java");
        report.put("statusCode", exit.getStatus());
        if (exit.getDescription() != null) {
            report.put("description", limitedDescription(exit.getDescription()));
        }
        byte[] marker = exit.getProcessStateSummary();
        if (marker != null) {
            String text = new String(marker, StandardCharsets.UTF_8);
            if (text.startsWith(GAME_MARKER)) {
                String[] version = text.substring(GAME_MARKER.length()).split("/", 2);
                if (version.length == 2 && version[0].matches("[1-9][0-9]{0,8}")) {
                    report.put("crashVersionCode", Integer.parseInt(version[0]));
                    report.put("crashVersionName", version[1]);
                }
            }
        }
        if (!nativeCrash || Build.VERSION.SDK_INT < 31) return;
        try (InputStream trace = exit.getTraceInputStream()) {
            if (trace != null) {
                byte[] data = readBounded(trace, MAX_TRACE);
                boolean truncated = data.length > MAX_TRACE;
                report.put("nativeTraceTruncated", truncated);
                if (!truncated && data.length != 0) {
                    report.put("nativeTraceBase64", Base64.encodeToString(data, Base64.NO_WRAP));
                }
            }
        } catch (IOException | RuntimeException error) {
            Log.w(TAG, "Native crash trace is no longer available", error);
        }
    }

    private static String firstFailure(String runtime) {
        String fatal = null;
        for (String line : runtime.split("\n")) {
            if (line.startsWith("first_runtime_failure=")) {
                return line.substring("first_runtime_failure=".length());
            }
            if (fatal == null && line.startsWith("fatal=")) fatal = line.substring("fatal=".length());
        }
        return fatal;
    }

    private static String limitedDescription(String text) {
        return text.substring(0, Math.min(1024, text.length()));
    }

    private static String tail(File file, int limit) {
        try (RandomAccessFile stream = new RandomAccessFile(file, "r")) {
            long size = stream.length();
            stream.seek(Math.max(0, size - limit));
            byte[] data = new byte[(int) Math.min(size, limit)];
            stream.readFully(data);
            String result = new String(data, StandardCharsets.UTF_8);
            if (size > limit) {
                int firstBreak = result.indexOf('\n');
                if (firstBreak != -1) result = result.substring(firstBreak + 1);
            }
            return result;
        } catch (IOException error) {
            return "";
        }
    }

    private static byte[] readBounded(InputStream input, int limit) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        while (bytes.size() <= limit) {
            int count = input.read(buffer, 0, Math.min(buffer.length, limit + 1 - bytes.size()));
            if (count < 0) break;
            bytes.write(buffer, 0, count);
        }
        return bytes.toByteArray();
    }

    private static AtomicFile pendingFile(Context context) {
        return new AtomicFile(new File(context.getFilesDir(), "crash/pending.json"));
    }

    private static SharedPreferences settings(Context context) {
        return context.getSharedPreferences("crash_reporter", Context.MODE_PRIVATE);
    }

    private static byte[] readPending(AtomicFile file) throws IOException {
        try (InputStream input = file.openRead()) {
            byte[] data = readBounded(input, MAX_REPORT);
            if (data.length > MAX_REPORT) throw new IOException("崩溃报告文件过大。");
            return data;
        } catch (FileNotFoundException absent) {
            return null;
        }
    }

    private static void writePending(AtomicFile file, byte[] data) throws IOException {
        if (data.length > MAX_REPORT) throw new IOException("崩溃报告文件过大。");
        FileOutputStream output = file.startWrite();
        try {
            output.write(data);
            file.finishWrite(output);
        } catch (IOException | RuntimeException error) {
            file.failWrite(output);
            throw error;
        }
    }

    private static long longField(byte[] json, String field) throws IOException {
        try {
            return new JSONObject(new String(json, StandardCharsets.UTF_8)).getLong(field);
        } catch (JSONException error) {
            throw new IOException("崩溃报告时间无效。", error);
        }
    }

    private static String stringField(byte[] json, String field) throws IOException {
        try {
            return new JSONObject(new String(json, StandardCharsets.UTF_8)).getString(field);
        } catch (JSONException error) {
            throw new IOException("崩溃报告编号无效。", error);
        }
    }
}
