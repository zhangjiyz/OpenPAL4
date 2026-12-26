package org.pal4.port;

import java.net.URL;

public final class AndroidUpdateGiteeContract {
    private static final String REPO = "owner/repo";
    private static final String FILE = "OpenPAL4-Android-0.1.5-arm64-update.apk";

    private static void check(boolean expected, String address, String repo, String name) throws Exception {
        if (AndroidUpdateClient.trustedAttachmentRedirect(new URL(address), repo, name) != expected) {
            throw new AssertionError(address);
        }
    }

    private static void rejectIndex(String json) throws Exception {
        try {
            AndroidUpdateClient.parseIndex(REPO, json);
            throw new AssertionError("invalid Android update index accepted: " + json);
        } catch (java.io.IOException expected) { }
    }

    private static void index() throws Exception {
        String hash = "a".repeat(64);
        String legacy = "{\"versionCode\":6,\"versionName\":\"0.1.5\",\"file\":\"" + FILE +
            "\",\"size\":100,\"sha256\":\"" + hash + "\",\"tag\":\"android-v0.1.5-c6\"}";
        AndroidUpdateClient.UpdateInfo update = AndroidUpdateClient.parseIndex(REPO, legacy);
        if (update.versionCode != 6 || !update.versionName.equals("0.1.5") ||
                !update.releaseNotes.isEmpty() || !update.coreVersion.isEmpty())
            throw new AssertionError("legacy index");
        String prefix = legacy.substring(0, legacy.length() - 1);
        String explicitAndroid = prefix + ",\"platform\":\"android\",\"portVersion\":\"0.1.5\",\"coreVersion\":\"97.1.0\"}";
        update = AndroidUpdateClient.parseIndex(REPO, explicitAndroid);
        if (!update.coreVersion.equals("97.1.0") || !update.isNewerThan(5) ||
                update.isNewerThan(6) || update.isNewerThan(7))
            throw new AssertionError("Android updates must compare only versionCode");
        update = AndroidUpdateClient.parseIndex(REPO, explicitAndroid.replace("97.1.0", "0.1.0"));
        if (!update.isNewerThan(5) || update.isNewerThan(6))
            throw new AssertionError("a lower core version must not affect Android updates");
        rejectIndex(explicitAndroid.replace("\"android\"", "\"switch\""));
        rejectIndex(explicitAndroid.replace("\"android\"", "\"windows\""));
        rejectIndex(legacy.replace("android-v0.1.5-c6", "core-v0.1.5"));
        rejectIndex(legacy.replace("android-v0.1.5-c6", "switch-v0.1.5"));
        rejectIndex(explicitAndroid.replace("\"portVersion\":\"0.1.5\"", "\"portVersion\":\"0.1.6\""));
        String json = "{\"versionCode\":6,\"versionName\":\"0.1.5\",\"file\":\"" + FILE +
            "\",\"size\":100,\"sha256\":\"" + hash + "\",\"tag\":\"android-v0.1.5-c6\",\"releaseNotes\":\"更新\\n\\ud83d\\ude80\"}";
        if (!AndroidUpdateClient.parseIndex(REPO, json).releaseNotes.equals("更新\n🚀"))
            throw new AssertionError("native UTF-8 JSON round trip");
        String boundary = "更".repeat(1200);
        if (!AndroidUpdateClient.parseIndex(REPO, prefix + ",\"releaseNotes\":\"" + boundary + "\"}").releaseNotes.equals(boundary))
            throw new AssertionError("release notes limit");
        for (String invalid : new String[] {"null", "12", "true", "{}", "\"" + "x".repeat(1201) + "\"",
                "\"a\\u0000b\"", "\"a\\u007fb\""}) {
            rejectIndex(prefix + ",\"releaseNotes\":" + invalid + "}");
        }
    }

    private static void indexRedirect() throws Exception {
        String path = "/owner/repo/raw/updates/android.json";
        if (!AndroidUpdateClient.indexUrl(REPO).toExternalForm().equals("https://gitee.com" + path))
            throw new AssertionError("must start from the Android manifest on updates");

        String cdn = "https://raw.giteeusercontent.com";
        String signed = cdn + path + "?signature=example";
        if (!AndroidUpdateClient.trustedIndexRedirect(new URL(signed), REPO) ||
                !AndroidUpdateClient.trustedIndexRedirect(new URL(cdn + ":443" + path), REPO))
            throw new AssertionError("valid Gitee raw redirect rejected");
        for (String invalid : new String[] {
                "https://untrusted.example" + path,
                "http://raw.giteeusercontent.com" + path,
                "https://user@raw.giteeusercontent.com" + path,
                cdn + ":8443" + path,
                signed + "#fragment",
                cdn + "/other/repo/raw/updates/android.json",
                cdn + "/owner/repo/raw/main/android.json",
                cdn + "/owner/repo/raw/updates/ios.json",
                cdn + "/owner/repo/raw/updates/latest.json",
                cdn + "/owner/repo/raw/android-update/latest.json",
                cdn + "/owner/repo/raw/updates/%61ndroid.json",
        }) {
            if (AndroidUpdateClient.trustedIndexRedirect(new URL(invalid), REPO))
                throw new AssertionError("unexpected manifest redirect accepted: " + invalid);
        }
    }

    private static void history() {
        String current = "【0.1.32 · 34】\n新功能";
        String recent = current + "\n\n【0.1.31 · 32】\n显示";
        String full = "【0.1.33 · 35】\n未发布\n\n" + recent + "\n\n【0.1.30 · 31】\n修复\n\n【0.1.29 · 30】\n已安装";
        AndroidUpdateNotes.Archive never = () -> { throw new AssertionError("unnecessary history request"); };
        if (!AndroidUpdateNotes.forUpgrade(32, 34, "0.1.32", recent, never).equals("【0.1.32】\n新功能") ||
            !AndroidUpdateNotes.forUpgrade(33, 34, "0.1.32", current, never).equals("【0.1.32】\n新功能") ||
            !AndroidUpdateNotes.forUpgrade(30, 34, "0.1.32", recent, () -> full)
                .equals("【0.1.32】\n新功能\n\n【0.1.31】\n显示\n\n【0.1.30】\n修复") ||
            !AndroidUpdateNotes.forUpgrade(30, 34, "0.1.32", current, () -> { throw new java.io.IOException(); })
                .equals("【0.1.32】\n新功能") ||
            !AndroidUpdateNotes.forUpgrade(30, 34, "0.1.32", current, () -> "过期").equals("【0.1.32】\n新功能") ||
            !AndroidUpdateNotes.forUpgrade(30, 34, "0.1.32", "旧清单", never).equals("旧清单"))
            throw new AssertionError("Android update history range or fallback");
    }

    public static void main(String[] args) throws Exception {
        history();
        // Android SDK android.jar contains JNI/JSON stubs, not a native library.
        // Run with --native when pal4_launcher is available on java.library.path.
        if (args.length == 1 && args[0].equals("--native")) index();
        indexRedirect();
        if (!AndroidUpdateRestart.matches(100, 200, 6, 6) ||
            AndroidUpdateRestart.matches(100, 200, 6, 5) ||
            AndroidUpdateRestart.matches(100, 200, 6, 7) ||
            AndroidUpdateRestart.matches(100, 200, 0, 0) ||
            AndroidUpdateRestart.matches(0, 200, 6, 6) ||
            AndroidUpdateRestart.matches(200, 100, 6, 6) ||
            AndroidUpdateRestart.matches(100, 100 + 31 * 60_000, 6, 6))
            throw new AssertionError("restart must match the recent requested update");
        check(true, "https://gitee.com/owner/repo/attach_files/123/download/" + FILE, REPO, FILE);
        check(true, "https://foruda.gitee.com/attach_file/123/" + FILE + "?token=example", REPO, FILE);
        check(true, "https://foruda.gitee.com/attach_file/123/latest.json", REPO, "latest.json");
        check(true, "https://foruda.gitee.com/attach_file/1796547838807691833/openpal4-android-0.1.6-arm64-update.apk?token=example",
            "betesla/OpenPAL4", "OpenPAL4-Android-0.1.6-arm64-update.apk");
        check(false, "https://foruda.gitee.com/ATTACH_FILE/123/" + FILE, REPO, FILE);
        check(false, "https://foruda.gitee.com/attach_file/123/" + FILE + ".zip", REPO, FILE);
        check(false, "http://foruda.gitee.com/attach_file/123/" + FILE, REPO, FILE);
        check(false, "https://foruda.gitee.com.evil.example/attach_file/123/" + FILE, REPO, FILE);
        check(false, "https://evil.example/attach_file/123/" + FILE, REPO, FILE);
        check(false, "https://foruda.gitee.com:8443/attach_file/123/" + FILE, REPO, FILE);
        check(false, "https://user@foruda.gitee.com/attach_file/123/" + FILE, REPO, FILE);
        check(false, "https://foruda.gitee.com/attach_file/123/" + FILE + "#fragment", REPO, FILE);
        check(false, "https://gitee.com/other/repo/attach_files/123/download/" + FILE, REPO, FILE);
        check(false, "https://gitee.com/owner/repo/attach_files/123/download/" + FILE + "?other=1", REPO, FILE);
        check(false, "https://foruda.gitee.com/attach_file/123/another.apk", REPO, FILE);
        check(false, "https://gitee.com/owner/repo/sign_in", REPO, FILE);
        check(false, "https://foruda.gitee.com/attach_file/123/%2e%2e/" + FILE, REPO, FILE);
        try {
            AndroidUpdateClient.check();
            throw new AssertionError("Empty configuration unexpectedly made a request");
        } catch (java.io.IOException error) {
            if (!error.getMessage().contains("Gitee") || !error.getMessage().contains("未配置")) throw error;
        }
        System.out.println("Gitee update URL/no-source contract: PASS" +
            (args.length == 1 && args[0].equals("--native") ? " (native index checked)" : " (native index not run)"));
    }
}
