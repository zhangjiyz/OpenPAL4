package org.pal4.port

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.nio.file.Files
import java.security.MessageDigest

/** The resource identity is pinned by the app, never by a release API response. */
internal object HdUiDownload {
    private const val REPO = "betesla/OpenPAL4"
    private const val LIMIT = 512L * 1024 * 1024
    private val safePart = Regex("[A-Za-z0-9][A-Za-z0-9._-]{0,99}")
    private val range = Regex("bytes ([0-9]+)-([0-9]+)/([0-9]+)")

    internal fun trusted(url: URL, tag: String, name: String): Boolean {
        if (url.protocol != "https" || url.userInfo != null || url.ref != null ||
            (url.port != -1 && url.port != 443)) return false
        val path = url.path
        return when (url.host.lowercase()) {
            "gitee.com" -> (url.query == null && path == "/$REPO/releases/download/$tag/$name") ||
                (url.query == null && Regex("/$REPO/attach_files/[0-9]+/download/" + Regex.escape(name)).matches(path))
            "foruda.gitee.com" -> Regex("/attach_file/[0-9]+/" + Regex.escape(name),
                RegexOption.IGNORE_CASE).matches(path)
            "github.com" -> url.query == null && path == "/$REPO/releases/download/$tag/$name"
            "release-assets.githubusercontent.com" -> path.startsWith("/") && !path.contains("..")
            else -> false
        }
    }

    private fun ordinary(file: File) = !Files.isSymbolicLink(file.toPath()) && file.isFile

    private suspend fun valid(file: File, size: Long, sha256: String): Boolean {
        if (!ordinary(file) || file.length() != size) return false
        val digest = MessageDigest.getInstance("SHA-256")
        val buffer = ByteArray(128 * 1024)
        file.inputStream().buffered().use { input ->
            while (true) {
                currentCoroutineContext().ensureActive()
                val n = input.read(buffer)
                if (n < 0) break
                if (n > 0) digest.update(buffer, 0, n)
            }
        }
        return SteamPackage.hex(digest.digest()) == sha256
    }

    suspend fun fetch(stage: File, tag: String, filename: String, size: Long, sha256: String,
                      progress: SteamProgress): File = withContext(Dispatchers.IO) {
        fetchFrom(stage, tag, filename, size, sha256, progress) { it.openConnection() as HttpURLConnection }
    }

    /** Injectable transport allows tests to simulate redirects and interrupted responses. */
    internal suspend fun fetchFrom(stage: File, tag: String, filename: String, size: Long, sha256: String,
                                   progress: SteamProgress, open: (URL) -> HttpURLConnection): File {
        require(safePart.matches(tag) && safePart.matches(filename) && ".." !in tag && ".." !in filename)
        require(size in 1..LIMIT && sha256.matches(Regex("[0-9a-f]{64}")))
        val base = stage.canonicalFile
        require(!Files.isSymbolicLink(stage.toPath()) && stage.isDirectory)
        val complete = File(base, filename)
        val part = File(base, "$filename.part")
        require(complete.canonicalFile == complete && part.canonicalFile == part &&
            !Files.isSymbolicLink(complete.toPath()) && !Files.isSymbolicLink(part.toPath()))
        if (valid(complete, size, sha256)) {
            progress.status("高清界面资源校验通过，已跳过下载。")
            return complete
        }
        if (complete.exists() && (!ordinary(complete) || !complete.delete()))
            throw IOException("无法清理损坏的高清资源缓存")
        if (part.exists() && !ordinary(part)) throw IOException("高清资源缓存路径无效")
        if (part.length() > size) {
            if (!part.delete()) throw IOException("无法清理高清资源下载缓存")
        }
        val hosts = listOf("https://gitee.com/$REPO/releases/download/$tag/$filename",
            "https://github.com/$REPO/releases/download/$tag/$filename")
        var last: IOException? = null
        progress.downloading("正在下载高清界面资源", "正在校验高清界面资源…", size) { stats ->
            var counted = part.takeIf(::ordinary)?.length() ?: 0L
            stats.advance(counted, false)
            for (host in hosts) {
                repeat(2) {
                    currentCoroutineContext().ensureActive()
                    try {
                        if (part.length() == size && !valid(part, size, sha256)) {
                            if (!part.delete()) throw IOException("无法清理损坏的高清资源缓存")
                            stats.advance(-counted, false); counted = 0
                        }
                        if (part.length() < size) {
                            val resumed = transfer(URL(host), tag, filename, part, size, counted, stats, open) {
                                counted = it
                            }
                            counted = resumed
                        }
                        if (!valid(part, size, sha256)) {
                            if (!part.delete()) throw IOException("无法清理损坏的高清资源缓存")
                            stats.advance(-counted, false); counted = 0
                            throw IOException("高清资源 SHA-256 校验失败")
                        }
                        if (!part.renameTo(complete)) throw IOException("无法保存已校验的高清资源包")
                        return@downloading
                    } catch (e: IOException) {
                        last = e
                        val actual = part.takeIf(::ordinary)?.length() ?: 0L
                        if (actual != counted) stats.advance(actual - counted, false)
                        counted = actual
                    }
                }
            }
            throw IOException("高清界面资源下载失败，请检查网络后重试。", last)
        }
        return complete
    }

    private suspend fun transfer(start: URL, tag: String, name: String, part: File, size: Long, offset: Long,
                                 stats: SteamDownloadStats, open: (URL) -> HttpURLConnection,
                                 counted: (Long) -> Unit): Long {
        var url = start
        repeat(4) { redirect ->
            currentCoroutineContext().ensureActive()
            if (!trusted(url, tag, name)) throw IOException("高清资源下载地址不受信任")
            val c = open(url)
            try {
                c.instanceFollowRedirects = false
                c.connectTimeout = 10000
                c.readTimeout = 15000
                c.setRequestProperty("Accept-Encoding", "identity")
                if (offset > 0) c.setRequestProperty("Range", "bytes=$offset-")
                val status = c.responseCode
                if (status in listOf(301, 302, 303, 307, 308)) {
                    if (redirect == 3) throw IOException("高清资源重定向次数过多")
                    url = URL(url, c.getHeaderField("Location") ?: throw IOException("高清资源重定向无目标"))
                    return@repeat
                }
                val append = when (status) {
                    200 -> false
                    416 -> {
                        if (offset > 0 && part.delete()) {
                            counted(0)
                            stats.advance(-offset, false)
                        }
                        throw IOException("高清资源服务器拒绝续传范围")
                    }
                    206 -> {
                        val parsed = range.matchEntire(c.getHeaderField("Content-Range") ?: "")
                            ?: throw IOException("高清资源续传范围无效")
                        if (parsed.groupValues[1].toLongOrNull() != offset ||
                            parsed.groupValues[2].toLongOrNull() != size - 1 ||
                            parsed.groupValues[3].toLongOrNull() != size)
                            throw IOException("高清资源续传范围不匹配")
                        true
                    }
                    else -> throw IOException("高清资源服务器返回 HTTP $status")
                }
                if (c.getHeaderField("Content-Encoding")?.let { !it.equals("identity", true) } == true)
                    throw IOException("高清资源传输编码无效")
                val expected = if (append) size - offset else size
                if (c.contentLengthLong >= 0 && c.contentLengthLong != expected)
                    throw IOException("高清资源长度不匹配")
                if (!append && offset > 0) {
                    stats.advance(-offset, false)
                    counted(0)
                }
                var count = if (append) offset else 0L
                FileOutputStream(part, append).buffered().use { output ->
                    stats.network(c.inputStream).buffered().use { input ->
                        val buffer = ByteArray(128 * 1024)
                        while (true) {
                            currentCoroutineContext().ensureActive()
                            val n = input.read(buffer)
                            if (n < 0) break
                            if (n == 0) continue
                            count += n
                            if (count > size) throw IOException("高清资源超过预期大小")
                            output.write(buffer, 0, n)
                            stats.advance(n.toLong(), true)
                            counted(count)
                        }
                    }
                }
                if (count != size) throw IOException("高清资源下载中断")
                return count
            } finally {
                c.disconnect()
            }
        }
        throw IOException("高清资源重定向次数过多")
    }
}
