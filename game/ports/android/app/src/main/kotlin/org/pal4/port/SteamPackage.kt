package org.pal4.port

import android.content.Context
import java.io.*
import java.nio.file.Files
import java.security.MessageDigest
import java.util.Locale
import java.util.concurrent.atomic.AtomicReference
import java.util.concurrent.atomic.AtomicInteger
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** Streams a temporary Steam download through the standard transactional importer. */
internal object SteamPackage {
    const val UI = "mods/openpal4/gamedatas/ui/"
    private const val BLOCK = 256 * 1024
    private data class Source(val name: String, val file: File, val size: Long)
    data class Item(val name: String, val file: File?, val size: Long, val digest: String, val crc: Long)
    private fun key(s: String) = s.lowercase(Locale.ROOT)
    fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(Locale.ROOT, it.toInt() and 255) }
    private fun ordinary(f: File) = !Files.isSymbolicLink(f.toPath()) && f.isFile
    private fun directory(f: File) = !Files.isSymbolicLink(f.toPath()) && f.isDirectory
    private fun children(dir: File): List<File> {
        require(directory(dir)) { "下载目录无效：$dir" }
        val files = dir.listFiles()?.toList() ?: throw IOException("无法读取目录：$dir")
        require(files.map { key(it.name) }.toSet().size == files.size) { "文件名大小写冲突：$dir" }
        return files.sortedBy { key(it.name) }
    }
    private fun child(dir: File, name: String) = children(dir).singleOrNull { key(it.name) == key(name) }
        ?: throw IOException("缺少下载目录：$name")
    fun expected(context: Context) = GameResourceCatalog.readStockCpks(context.assets.open("steam/cpks.txt"))
    fun uiIndex(index: ByteArray): List<Item> {
        val items = mutableListOf<Item>()
        val names = mutableSetOf<String>()
        index.inputStream().bufferedReader(Charsets.UTF_8).useLines { lines ->
            lines.forEach { line ->
                val parts = line.split('\t')
                require(parts.size == 4 && parts[0].matches(Regex("0|[1-9][0-9]*")) &&
                    parts[1].matches(Regex("[0-9a-f]{64}")) && parts[2].matches(Regex("0|[1-9][0-9]*"))) { "高清界面清单无效" }
                val size = parts[0].toLongOrNull() ?: throw IOException("高清界面文件大小无效")
                val crc = parts[2].toLongOrNull() ?: throw IOException("高清界面 CRC 无效")
                require(size <= 32L * 1024 * 1024 * 1024 && crc <= 0xffffffffL &&
                    parts[3].isNotEmpty() && !parts[3].startsWith('/') && !parts[3].contains('\\') &&
                    parts[3].split('/').none { it.isEmpty() || it == "." || it == ".." } &&
                    names.add(key(parts[3]))) { "高清界面路径或 CRC 无效：${parts[3]}" }
                items.add(Item(UI + parts[3], null, size, parts[1], crc))
            }
        }
        require(items.isNotEmpty()) { "缺少高清界面资源" }
        return items
    }
    // Only the active, authorized manifest is eligible. A previous partial
    // transfer may contain files that no longer belong to the current build.
    private fun resourceSources(root: File, destination: File, plan: SteamResourcePlan): List<Source> {
        val base = root.canonicalFile
        val installed = destination.canonicalFile
        return plan.names.sorted().map { name ->
            val file = File(if (name in plan.installed) installed else base, name)
            require(name.startsWith("gamedata/") && file.canonicalFile == file && ordinary(file)) {
                "游戏资源路径或文件无效：$name"
            }
            Source(name, file, file.length())
        }
    }
    private fun saveSources(root: File): List<Source> {
        val pattern = Regex("([0-9]{1,4})\\.(dat|png|bmp|jpg|jpeg)")
        val candidates = children(child(root, "save")).mapNotNull { f ->
            pattern.matchEntire(key(f.name))?.let { Triple(f, it.groupValues[1].toInt(), it.groupValues[2]) }
        }
        val slots = candidates.filter { it.third == "dat" }.map { it.second }.toSet()
        require(slots.isNotEmpty()) { "Steam 云存档中没有编号存档" }
        val selected = candidates.filter { it.second in slots }
        val names = selected.map { "save/${it.second}.${it.third}" }
        require(names.toSet().size == names.size) { "Steam 云存档编号重复" }
        return selected.mapIndexed { i, item ->
            require(ordinary(item.first) && item.first.length() in 1..(64L * 1024 * 1024)) { "存档文件无效：${item.first}" }
            Source(names[i], item.first, item.first.length())
        }
    }
    data class Result(val savedSlots: Int, val skippedSlots: Int)

    fun install(context: Context, root: File, destination: File, resources: SteamResourcePlan?,
                overwrite: Boolean, progress: SteamProgress, hd: HdUiResources? = null): Result {
        val savesOnly = resources == null
        require(!savesOnly || hd == null)
        val kind = if (savesOnly) "云存档" else "游戏资源"
        progress.status("正在检查${kind}文件清单…")
        val sources = if (resources == null) saveSources(root) else resourceSources(root, destination, resources)
        // With a verified existing UI the native importer accepts a game-only stream.
        val ui = hd?.members.orEmpty()
        val expected = if (savesOnly) emptyMap() else expected(context)
        val sourceSize = sources.sumOf { it.size }
        val uiSize = ui.sumOf { it.size }
        require(sources.size + ui.size <= 50000 && sourceSize + uiSize <= 32L * 1024 * 1024 * 1024) { "下载内容超过导入限制" }
        var scannedFiles = 0
        val scan = progress.meter("正在校验$kind", "正在准备写入$kind…") {
            "  $scannedFiles / ${sources.size} 个文件"
        }
        var scanned = 0L
        val buffer = ByteArray(BLOCK)
        val seen = mutableSetOf<String>()
        val items = sources.map { source ->
            val digest = MessageDigest.getInstance("SHA-256")
            val crc = CRC32()
            var count = 0L
            FileInputStream(source.file).use { input ->
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    if (n == 0) continue
                    count += n
                    digest.update(buffer, 0, n); crc.update(buffer, 0, n)
                    scan(scanned + count, sourceSize)
                }
            }
            require(count == source.size) { "读取时文件大小发生变化：${source.name}" }
            scanned += count
            ++scannedFiles
            val hash = hex(digest.digest())
            if (key(source.name).endsWith(".cpk")) {
                val name = key(source.name)
                require(expected[name] == hash && seen.add(name)) { "原版 CPK 校验失败：${source.name}" }
            }
            Item(source.name, source.file, source.size, hash, crc.value)
        } + ui
        if (!savesOnly) require(seen == expected.keys) { "下载内容缺少原版 CPK：${(expected.keys - seen).take(3).joinToString()}" }
        val manifest = buildString {
            append(if (savesOnly) "OPENPAL4-SAVE-1\n" else "OPENPAL4-DATA-1\n")
            items.forEach { append(it.size).append('\t').append(it.digest).append('\t').append(it.name).append('\n') }
        }.toByteArray(Charsets.UTF_8)
        require(manifest.size <= 8 * 1024 * 1024) { "资源清单过大" }
        // A sibling of the download tree, never an installed directory. The
        // caller clears it after success, rollback or an interrupted attempt.
        val trees = if (savesOnly) null else Files.createDirectory(File(root, TREE_STAGE).toPath())
        val streamed = AtomicInteger()
        val write = progress.meter("正在写入并核验$kind", "正在核对包尾和文件清单…") {
            "  ${streamed.get()} / ${items.size} 个文件"
        }
        val input = PipedInputStream(BLOCK)
        val output = PipedOutputStream(input)
        val failure = AtomicReference<Throwable>()
        val writer = Thread({
            try {
                ZipOutputStream(BufferedOutputStream(output)).use { zip ->
                    val copyBuffer = ByteArray(BLOCK)
                    fun put(item: Item, source: InputStream) {
                        val entry = ZipEntry(item.name).apply { method = ZipEntry.STORED; size = item.size; compressedSize = item.size; crc = item.crc }
                        zip.putNextEntry(entry)
                        val hash = MessageDigest.getInstance("SHA-256")
                        var count = 0L
                        while (true) {
                            val n = source.read(copyBuffer)
                            if (n < 0) break
                            if (n == 0) continue
                            count += n
                            require(count <= item.size) { "导入时文件变大：${item.name}" }
                            zip.write(copyBuffer, 0, n); hash.update(copyBuffer, 0, n)
                        }
                        require(count == item.size && hex(hash.digest()) == item.digest) { "导入时文件发生变化：${item.name}" }
                        zip.closeEntry()
                        if (item.name != "manifest.tsv") streamed.incrementAndGet()
                    }
                    val manifestCrc = CRC32().apply { update(manifest) }.value
                    val manifestHash = hex(MessageDigest.getInstance("SHA-256").digest(manifest))
                    put(Item("manifest.tsv", null, manifest.size.toLong(), manifestHash, manifestCrc), ByteArrayInputStream(manifest))
                    for (item in items) {
                        if (item.file == null) break
                        FileInputStream(item.file).use { put(item, it) }
                    }
                    if (hd != null) ZipInputStream(hd.archive.inputStream().buffered()).use { archive ->
                        for (item in ui) {
                            val entry = archive.nextEntry ?: throw IOException("高清界面文件不完整")
                            require(!entry.isDirectory && entry.name == item.name.removePrefix(UI) && entry.method == ZipEntry.DEFLATED) { "高清界面内容与清单不符：${item.name}" }
                            put(item, archive)
                            archive.closeEntry()
                        }
                        require(archive.nextEntry == null) { "高清界面含未列入清单的文件" }
                    }
                }
            } catch (e: Throwable) { failure.set(e); try { output.close() } catch (_: IOException) {} }
        }, "platform-package-writer").apply { isDaemon = true; start() }
        val importing = object : UserDataPackage.Progress {
            override fun update(done: Long, total: Long) = write(done, total)
            override fun publishing(done: Int, total: Int) = progress.publishing(savesOnly, done, total)
        }
        try {
            val result = if (savesOnly) UserDataPackage.installSaves(destination.toPath(), input, overwrite, importing)
                         else UserDataPackage.installSteam(destination.toPath(), input, importing, checkNotNull(trees))
            writer.join()
            failure.get()?.let { throw IOException("读取下载文件失败", it) }
            return Result(result.savedSlots, result.skippedSlots)
        } catch (e: Throwable) {
            try { input.close() } catch (_: IOException) {}
            writer.join()
            failure.get()?.let { if (it !== e) e.addSuppressed(it) }
            throw e
        }
    }
    const val TREE_STAGE = ".install-trees"
}
