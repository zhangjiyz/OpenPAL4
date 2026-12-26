package org.pal4.port;

import java.io.IOException;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Only notes come from the archive. The APK identity always comes from the OTA index. */
final class AndroidUpdateNotes {
    private static final Pattern HEADER = Pattern.compile(
        "(?m)^【([0-9]+\\.[0-9]+\\.[0-9]+) · ([1-9][0-9]{0,9})】\\n");

    interface Archive { String read() throws IOException; }

    private AndroidUpdateNotes() {}

    static String forUpgrade(int installed, int target, String version, String notes, Archive archive) {
        if (installed >= target) return notes;
        String heading = "【" + version + " · " + target + "】\n";
        if (!notes.startsWith(heading)) return notes; // A classic single-release manifest.
        String local = select(notes, installed, target);
        if (local == null) return notes;
        if (covers(notes, installed)) return local;
        try {
            String all = archive.read().replace("\r\n", "\n");
            int start = all.indexOf(heading);
            // main may be ahead of the published channel, or a CDN may still have older notes.
            if (start >= 0 && (start == 0 || all.charAt(start - 1) == '\n') && all.startsWith(notes, start)) {
                String expanded = select(all.substring(start), installed, target);
                if (expanded != null) return expanded;
            }
        } catch (IOException ignored) {
            // An unavailable history must not prevent downloading a verified update.
        }
        return local;
    }

    private static boolean covers(String text, int installed) {
        Matcher headers = HEADER.matcher(text);
        while (headers.find()) if (Long.parseLong(headers.group(2)) <= (long) installed + 1) return true;
        return false;
    }

    private static String select(String text, int installed, int target) {
        Matcher headers = HEADER.matcher(text);
        long previous = (long) target + 1;
        int end = text.length();
        while (headers.find()) {
            long code = Long.parseLong(headers.group(2));
            if (code >= previous) return null;
            if (code <= installed) {
                end = headers.start();
                break;
            }
            previous = code;
        }
        return HEADER.matcher(text.substring(0, end).trim()).replaceAll("【$1】\n");
    }
}
