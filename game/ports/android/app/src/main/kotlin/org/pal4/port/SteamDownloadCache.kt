package org.pal4.port

import `in`.dragonbra.javasteam.types.ChunkData
import `in`.dragonbra.javasteam.types.FileData
import `in`.dragonbra.javasteam.util.Strings
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest

/** Only app-owned Steam staging trees. Never reads an installed game or a save directory. */
internal class SteamDownloadCache(
    private val root: File, private val other: File?, files: Collection<FileData>
) {
    // The first test build used random temporary names. Index those by the first
    // complete chunk of the authorized manifest, then verify every chunk on reuse.
    private val legacy = buildMap<String, MutableList<File>> {
        val oldName = Regex("steam-[0-9]+\\.part")
        for (dir in listOfNotNull(root, other)) {
            for (part in dir.listFiles().orEmpty()) {
                if (!oldName.matches(part.name) || !regular(part)) continue
                val length = part.length()
                // A one-chunk file shorter than the partial cannot be its original.
                val candidates = files.asSequence().filter { it.totalSize >= length }
                    .map { it.chunks.first().uncompressedLength }.filter { it <= length }.toSet()
                if (candidates.isEmpty()) continue
                val head = ByteArray(candidates.max())
                try {
                    RandomAccessFile(part, "r").use { it.readFully(head) }
                } catch (_: IOException) { continue }
                for (count in candidates) {
                    val digest = MessageDigest.getInstance("SHA-1")
                    digest.update(head, 0, count)
                    getOrPut(Strings.toHex(digest.digest())) { mutableListOf() }.add(part)
                }
            }
        }
    }

    private fun regular(file: File) = file.isFile && !Files.isSymbolicLink(file.toPath()) && file.canonicalFile == file

    private fun readVerified(input: RandomAccessFile, chunk: ChunkData): ByteArray? {
        val data = ByteArray(chunk.uncompressedLength)
        try {
            if (input.length() < chunk.offset + data.size) return null
            input.seek(chunk.offset)
            input.readFully(data)
        } catch (_: IOException) { return null }
        return data.takeIf { MessageDigest.getInstance("SHA-1").digest(it).contentEquals(chunk.chunkID) }
    }

    suspend fun receive(path: String, file: FileData, advance: (Long, Boolean) -> Unit,
                        fetch: suspend (ChunkData) -> ByteArray) {
        val target = File(root, path)
        val tag = Strings.toHex(MessageDigest.getInstance("SHA-256").digest(path.toByteArray()))
        val part = File(root, "resume-$tag.part")
        if (Files.isSymbolicLink(part.toPath()) || part.canonicalFile != part) throw IOException("下载缓存路径无效")
        val sources = mutableListOf<File>()
        if (other != null) {
            sources.add(File(other, path))
            sources.add(File(other, part.name))
        }
        sources.addAll(legacy[Strings.toHex(file.chunks.first().chunkID!!)].orEmpty())
        val readers = mutableMapOf<File, RandomAccessFile>()
        val used = mutableSetOf<File>()
        try {
            for (source in sources) {
                try {
                    if (regular(source)) readers[source] = RandomAccessFile(source, "r")
                } catch (_: IOException) { /* A removed, optional source never changes the destination. */ }
            }
            val digest = MessageDigest.getInstance("SHA-1")
            RandomAccessFile(part, "rw").use { output ->
                for (chunk in file.chunks) {
                    currentCoroutineContext().ensureActive()
                    val existing = readVerified(output, chunk)
                    val cached = existing ?: readers.firstNotNullOfOrNull { (src, input) ->
                        readVerified(input, chunk)?.also { used.add(src) }
                    }
                    val data = cached ?: fetch(chunk)
                    if (existing == null) {
                        output.seek(chunk.offset)
                        output.write(data)
                    }
                    digest.update(data)
                    advance(data.size.toLong(), cached == null)
                }
                if (!digest.digest().contentEquals(file.fileHash)) throw IOException("Steam 文件完整性校验失败")
                output.setLength(file.totalSize)
            }
            currentCoroutineContext().ensureActive()
            Files.move(part.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
        } finally {
            readers.values.forEach { runCatching { it.close() } }
        }
        // Only discard a superseded cache file after verified publication on the selected volume.
        for (source in used) if (source.length() <= file.totalSize && regular(source)) source.delete()
    }
}
