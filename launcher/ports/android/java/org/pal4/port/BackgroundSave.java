package org.pal4.port;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

/** Lightweight launcher probe only; the game validates the complete archive on load. */
final class BackgroundSave {
    private static final byte[] FLAG = "GA_SERIALIZE_FLAG".getBytes(StandardCharsets.US_ASCII);

    private BackgroundSave() {}

    static boolean available(File root) {
        File checkpoint = new File(root, ".resume/save/0.dat");
        if (!checkpoint.isFile()) return false;
        try (RandomAccessFile input = new RandomAccessFile(checkpoint, "r")) {
            // The initial string has a variable byte length. Never allocate from it.
            long length = Integer.toUnsignedLong(Integer.reverseBytes(input.readInt()));
            long offset = 4L + length + 52;
            if (offset + 4 + FLAG.length > input.length()) return false;
            input.seek(offset);
            if (Integer.reverseBytes(input.readInt()) != FLAG.length) return false;
            byte[] marker = new byte[FLAG.length];
            input.readFully(marker);
            return Arrays.equals(FLAG, marker);
        } catch (IOException unavailable) {
            return false;
        }
    }
}
