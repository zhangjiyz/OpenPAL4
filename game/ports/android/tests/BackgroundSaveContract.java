package org.pal4.port;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

public final class BackgroundSaveContract {
    private static void check(Path root, boolean expected) {
        if (BackgroundSave.available(root.toFile()) != expected) throw new AssertionError("checkpoint availability");
    }

    public static void main(String[] args) throws Exception {
        Path root = Files.createTempDirectory("pal4-continue-");
        Path ordinary = root.resolve("save/0.dat");
        Path checkpoint = root.resolve(".resume/save/0.dat");
        try {
            Files.createDirectories(ordinary.getParent());
            Files.createDirectories(checkpoint.getParent());
            for (int length : new int[]{0, 7, 513, 4097}) {
                ByteBuffer buffer = ByteBuffer.allocate(4 + length + 52 + 4 + 17).order(ByteOrder.LITTLE_ENDIAN);
                buffer.putInt(length);
                buffer.position(4 + length + 52);
                buffer.putInt(17).put("GA_SERIALIZE_FLAG".getBytes(StandardCharsets.US_ASCII));
                Files.write(ordinary, buffer.array());
                check(root, false);
                Files.write(checkpoint, buffer.array());
                check(root, true);
                Files.write(checkpoint, Arrays.copyOf(buffer.array(), buffer.capacity() - 1));
                check(root, false);
                Files.write(checkpoint, buffer.putInt(4 + length + 52, 16).array());
                check(root, false);
                buffer.putInt(4 + length + 52, 17).put(buffer.capacity() - 1, (byte)'X');
                Files.write(checkpoint, buffer.array());
                check(root, false);
                Files.delete(checkpoint);
            }
            Files.write(checkpoint, new byte[]{-1, -1, -1, -1});
            check(root, false);
        } finally {
            Files.deleteIfExists(checkpoint);
            Files.deleteIfExists(checkpoint.getParent());
            Files.deleteIfExists(root.resolve(".resume"));
            Files.deleteIfExists(ordinary);
            Files.deleteIfExists(ordinary.getParent());
            Files.deleteIfExists(root);
        }
    }
}
