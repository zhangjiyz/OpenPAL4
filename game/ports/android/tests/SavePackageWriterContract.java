package org.pal4.port;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Comparator;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

public final class SavePackageWriterContract {
    private static void rejected(Path root) throws IOException {
        try { new SavePackageWriter(root.toFile(), n -> {}); }
        catch (IOException expected) { return; }
        throw new AssertionError("invalid save tree accepted");
    }

    public static void main(String[] args) throws Exception {
        Path root = Files.createTempDirectory("pal4-export-");
        try {
            Path save = Files.createDirectory(root.resolve("save"));
            Path dat = save.resolve("0001.DAT");
            Files.write(save.resolve("1.png"), new byte[]{4, 5});
            Files.write(save.resolve("2.jpg"), new byte[]{9});
            Files.write(save.resolve("note.txt"), new byte[]{8});
            Files.createDirectories(root.resolve(".resume/save"));
            Files.write(root.resolve(".resume/save/0.dat"), new byte[]{6});
            rejected(root);
            Files.write(dat, new byte[]{1, 2, 3});
            Path out = root.resolve("backup.pal4save");
            SavePackageWriter writer = new SavePackageWriter(root.toFile(), n -> {});
            writer.write(Files.newOutputStream(out), n -> {});
            try (ZipFile zip = new ZipFile(out.toFile())) {
                if (zip.size() != 3 || !zip.entries().nextElement().getName().equals("manifest.tsv")
                        || zip.getEntry("save/1.dat").getMethod() != ZipEntry.STORED
                        || zip.getEntry("save/1.png").getSize() != 2)
                    throw new AssertionError("unexpected backup members");
                String index = new String(zip.getInputStream(zip.getEntry("manifest.tsv")).readAllBytes(),
                    java.nio.charset.StandardCharsets.UTF_8);
                if (!index.startsWith("OPENPAL4-SAVE-1\n3\t039058c6f2c0cb492c533b0a4d14ef77cc0f78abccced5287d84a1a2011cfb81\tsave/1.dat\n"))
                    throw new AssertionError(index);
            }
            Files.write(dat, new byte[]{3, 2, 1});
            boolean failed = false;
            try { writer.write(new ByteArrayOutputStream(), n -> {}); }
            catch (IOException expected) { failed = true; }
            if (!failed) throw new AssertionError("concurrent change not detected");
            Files.write(save.resolve("1.dat"), new byte[]{7});
            rejected(root);
        } finally {
            try (var files = Files.walk(root)) {
                for (Path path : files.sorted(Comparator.reverseOrder()).toList()) Files.deleteIfExists(path);
            }
        }
    }
}
