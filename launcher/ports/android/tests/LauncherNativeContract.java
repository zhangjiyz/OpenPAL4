package org.pal4.port;

import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;

/** Run on the host with the same launcher JNI sources as the Android APK. */
public final class LauncherNativeContract {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError("launcher contract");
    }

    public static void main(String[] args) throws Exception {
        LauncherFlow flow = new LauncherFlow();
        try (flow) {
            check(flow.beginCheck() && flow.checking() && !flow.busy());
            check(flow.finishCheck(true, true, 100) && !flow.download());
            check(flow.details(true) && flow.details(false) && !flow.download()); // Later
            check(flow.details(true) && flow.download() && flow.busy());
            // Hiding the popup must not cancel or start another transfer.
            check(flow.details(false) && flow.busy() && !flow.download() && !flow.beginCheck());
            check(flow.progress(40, 100) == 40 && flow.finishDownload(false));
            check(!flow.busy() && !flow.download()); // retry from details, not automatically
            check(flow.details(true) && flow.download() && flow.busy());
            // Timeout while the dialog stays visible: re-arm its Retry button.
            check(flow.finishDownload(false) && flow.details(true) && !flow.busy());
            check(!flow.beginCheck() && flow.download() && !flow.download());
            check(flow.progress(25, 100) == 25 && flow.finishDownload(true));
            check(!flow.beginImport(true));
            flow.endInstall();
            check(flow.beginCheck() && flow.beginImport(false));
            check(!flow.finishCheck(true, true, 100));
            flow.finishImport(false);
            check(!flow.busy() && flow.beginCheck());
        }
        check(!flow.finishCheck(true, true, 100)); // callback after Activity destruction
        if (args.length == 0) return;
        Path root = Path.of(args[0]), file = Path.of(args[1]);
        Path save = root.resolve("save/0.dat");
        Files.createDirectories(save.getParent());
        Files.writeString(save, "keep");
        Path gameData = root.resolve("gamedata");
        String fresh = UserDataPackage.readinessError(root);
        check(fresh.contains("尚未导入") && !Files.exists(gameData));
        for (String folder : new String[]{"Music", "PALWorld", "PALSound"})
            Files.createDirectories(gameData.resolve(folder));
        check(UserDataPackage.readinessError(root).equals(fresh));
        try {
            UserDataPackage.install(root, new java.io.ByteArrayInputStream(new byte[]{'R','S','T',26}),
                false, (done, total) -> { throw new AssertionError("unexpected payload progress"); });
            throw new AssertionError("raw CPK accepted");
        } catch (IOException expected) {
            check(expected.getMessage().contains(".cpk") && expected.getMessage().contains(".pal4data"));
        }
        check(UserDataPackage.readinessError(root).equals(fresh));
        long[] progress = {0, 0};
        UserDataPackage.Result result = UserDataPackage.install(root, Files.newInputStream(file), true,
            (done, total) -> { progress[0] = done; progress[1] = total; });
        check(progress[0] > 0 && progress[0] == progress[1]);
        check(result.skippedSlots == 1 && result.savedSlots == 0 && Files.readString(save).equals("keep"));
        check(UserDataPackage.readinessError(root).isEmpty());
        Files.delete(gameData.resolve("2d.cpk"));
        check(UserDataPackage.readinessError(root).contains("gamedata/2d.cpk"));
        Files.delete(save);
        result = UserDataPackage.install(root, Files.newInputStream(file), true, null);
        check(result.savedSlots == 1 && Files.size(save) > 0);
        try {
            UserDataPackage.install(root, new InputStream() {
                @Override public int read() throws IOException { throw new IOException("pipe closed"); }
            }, false, null);
            throw new AssertionError("broken stream accepted");
        } catch (IOException expected) {
            check("pipe closed".equals(expected.getMessage()));
        }
        check(UserDataPackage.readinessError(root).isEmpty());
        Path savesOnly = root.resolveSibling("存档迁移");
        Path packageFile = Path.of(args[1] + ".pal4save");
        Path previous = savesOnly.resolve("save/0.dat");
        Files.createDirectories(previous.getParent());
        Files.writeString(previous, "keep");
        Files.writeString(previous.resolveSibling("0.jpg"), "old");
        Files.writeString(previous.resolveSibling("3.dat"), "other");
        result = UserDataPackage.installSaves(savesOnly, Files.newInputStream(packageFile), false, null);
        check(result.skippedSlots == 1 && Files.readString(previous).equals("keep"));
        result = UserDataPackage.installSaves(savesOnly, Files.newInputStream(packageFile), true, null);
        check(result.savedSlots == 1 && Files.readString(previous).contains("an actual game save"));
        check(Files.readString(previous.resolveSibling("3.dat")).equals("other"));
        check(!Files.exists(previous.resolveSibling("0.jpg")) && Files.exists(previous.resolveSibling("0.png")));
        check(!Files.exists(savesOnly.resolve("gamedata")));
        try (var backups = Files.list(previous.resolveSibling(".openpal4-save-backups"))) {
            var backup = backups.findFirst().orElseThrow();
            check(Files.readString(backup.resolve("0.dat")).equals("keep") &&
                  Files.readString(backup.resolve("0.jpg")).equals("old"));
        }
        try {
            UserDataPackage.installSaves(savesOnly, Files.newInputStream(file), true, null);
            throw new AssertionError("data package accepted as saves");
        } catch (IOException expected) {
            check(!Files.exists(savesOnly.resolve("gamedata")));
        }
        System.out.println("Launcher JNI: state, archives, overwrite, backups, stream errors PASS");
    }
}
