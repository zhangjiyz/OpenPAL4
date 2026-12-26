package org.pal4.port;

import java.io.BufferedOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.TreeMap;
import java.util.function.IntConsumer;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** OPENPAL4-SAVE-1: importer reads manifest first, without seeking or ZIP descriptors. */
final class SavePackageWriter {
    private static final Pattern SLOT = Pattern.compile("([0-9]{1,4})\\.(dat|png|bmp|jpg|jpeg)");
    private static final int LIMIT = 64 << 20;
    private final List<Member> members = new ArrayList<>();
    private final byte[] manifest;
    private final long total;

    private static final class Member {
        final File source;
        final String name;
        final long size, crc;
        Member(File source, String name, long size, long crc) {
            this.source = source;
            this.name = name;
            this.size = size;
            this.crc = crc;
        }
    }

    SavePackageWriter(File root, IntConsumer progress) throws IOException {
        File dir = new File(root, "save");
        File[] files = Files.isDirectory(dir.toPath(), LinkOption.NOFOLLOW_LINKS) ? dir.listFiles() : null;
        if (files == null && dir.exists()) throw new IOException("无法读取存档目录，请检查存储位置");
        TreeMap<String, File> candidates = new TreeMap<>();
        Set<Integer> slots = new HashSet<>();
        if (files != null) for (File file : files) {
            Matcher match = SLOT.matcher(file.getName().toLowerCase(Locale.ROOT));
            if (!match.matches() || !Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS)) continue;
            int slot = Integer.parseInt(match.group(1));
            String ext = match.group(2);
            if ("dat".equals(ext)) slots.add(slot);
            else if (file.length() == 0) continue;
            if (candidates.put(slot + "." + ext, file) != null)
                throw new IOException("同一槽位存在多个同类文件，请检查存档：" + slot);
        }
        if (slots.isEmpty()) throw new IOException("当前存储位置没有可导出的存档");
        long bytes = 0;
        for (String name : candidates.keySet()) {
            if (!slots.contains(Integer.parseInt(name.substring(0, name.indexOf('.'))))) continue;
            File file = candidates.get(name);
            long size = file.length();
            if (size == 0 || size > LIMIT) throw new IOException("存档文件为空或超过 64 MB：" + name);
            bytes += size;
            if (bytes > (32L << 30) || members.size() >= 50000) throw new IOException("存档包超过导入器限制");
            members.add(new Member(file, "save/" + name, size, 0));
        }
        total = bytes;
        StringBuilder index = new StringBuilder("OPENPAL4-SAVE-1\n");
        MessageDigest sha;
        try { sha = MessageDigest.getInstance("SHA-256"); }
        catch (NoSuchAlgorithmException e) { throw new IOException(e); }
        byte[] buffer = new byte[65536];
        long done = 0;
        progress.accept(0);
        for (int i = 0; i < members.size(); i++) {
            Member member = members.get(i);
            CRC32 crc = new CRC32();
            try (InputStream in = Files.newInputStream(member.source.toPath())) {
                long count = 0;
                for (int n; (n = in.read(buffer)) != -1;) {
                    count += n;
                    if (count > member.size) throw new IOException("存档已变化，请重新导出");
                    crc.update(buffer, 0, n);
                    sha.update(buffer, 0, n);
                }
                if (count != member.size) throw new IOException("存档已变化，请重新导出");
            }
            members.set(i, new Member(member.source, member.name, member.size, crc.getValue()));
            index.append(member.size).append('\t');
            for (byte b : sha.digest()) index.append(Character.forDigit((b & 255) >>> 4, 16))
                                            .append(Character.forDigit(b & 15, 16));
            index.append('\t').append(member.name).append('\n');
            done += member.size;
            progress.accept((int)(done * 45 / total));
        }
        manifest = index.toString().getBytes(StandardCharsets.UTF_8);
    }

    private static ZipEntry entry(String name, long size, long crc) {
        ZipEntry entry = new ZipEntry(name);
        entry.setMethod(ZipEntry.STORED);
        entry.setSize(size);
        entry.setCompressedSize(size);
        entry.setCrc(crc);
        return entry;
    }

    // A concurrent slot replacement fails the STORED member's length/CRC check.
    void write(OutputStream stream, IntConsumer progress) throws IOException {
        try (ZipOutputStream zip = new ZipOutputStream(new BufferedOutputStream(stream))) {
            CRC32 crc = new CRC32();
            crc.update(manifest);
            zip.putNextEntry(entry("manifest.tsv", manifest.length, crc.getValue()));
            zip.write(manifest);
            zip.closeEntry();
            long done = 0;
            for (Member member : members) {
                zip.putNextEntry(entry(member.name, member.size, member.crc));
                Files.copy(member.source.toPath(), zip);
                zip.closeEntry();
                done += member.size;
                progress.accept(45 + (int)(done * 54 / total));
            }
        }
    }
}
