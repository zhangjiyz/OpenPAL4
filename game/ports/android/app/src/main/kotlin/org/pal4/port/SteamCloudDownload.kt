package org.pal4.port

import `in`.dragonbra.javasteam.enums.EResult
import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesCloudSteamclient.CCloud_ClientFileDownload_Request
import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesCloudSteamclient.CCloud_ClientFileDownload_Response
import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesCloudSteamclient.CCloud_GetAppFileChangelist_Request
import `in`.dragonbra.javasteam.rpc.service.Cloud
import `in`.dragonbra.javasteam.steam.handlers.steamunifiedmessages.SteamUnifiedMessages
import `in`.dragonbra.javasteam.steam.steamclient.SteamClient
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.zip.ZipInputStream
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout

/** Read-only snapshot of the logged-in player's Steam Cloud save files. */
internal object SteamCloudDownload {
    private const val APP_ID = 681820
    private const val MAX_FILE = 64L * 1024 * 1024
    private val saveName = Regex("^(?:%GameInstall%/?|)save/([0-9]{1,4})\\.(dat|png|bmp|jpg|jpeg)$", RegexOption.IGNORE_CASE)

    private class DownloadFailure(message: String) : IOException(message)

    internal fun remoteName(prefix: String, filename: String): String {
        val separator = if (prefix.isEmpty() || prefix.endsWith('/') || prefix.endsWith('\\') || prefix.endsWith('%')) "" else "/"
        return prefix + separator + filename
    }

    internal fun localName(remote: String): String? {
        val match = saveName.matchEntire(remote.replace('\\', '/')) ?: return null
        return "${match.groupValues[1].toInt()}.${match.groupValues[2].lowercase()}"
    }

    internal fun validateDownloadInfo(
        info: CCloud_ClientFileDownload_Response.Builder, size: Long, sha: ByteArray,
    ): Long {
        val fileSize = info.fileSize.toLong() and 0xffffffffL
        if ((info.hasAppid() && info.appid != APP_ID) || info.isExplicitDelete || info.encrypted || !info.useHttps ||
            !info.hasFileSize() || fileSize > MAX_FILE ||
            (info.hasRawFileSize() && (info.rawFileSize.toLong() and 0xffffffffL) != size) ||
            (info.hasShaFile() && !info.shaFile.toByteArray().contentEquals(sha))) {
            throw DownloadFailure("Steam 云存档下载信息无效或已发生变化")
        }
        return fileSize
    }

    internal fun copyVerified(
        source: InputStream, output: OutputStream, compressed: Boolean, rawSize: Long,
        expectedSha: ByteArray, progress: (Long) -> Unit = {},
    ) {
        if (rawSize < 0 || rawSize > MAX_FILE || expectedSha.size != 20) {
            throw DownloadFailure("Steam 云存档信息无效")
        }
        val digest = MessageDigest.getInstance("SHA-1")
        val zip = if (compressed) ZipInputStream(source) else null
        if (zip != null && (zip.nextEntry == null)) {
            throw DownloadFailure("Steam 云存档压缩包无效")
        }
        val input = zip ?: source
        val buffer = ByteArray(32 * 1024)
        var written = 0L
        while (true) {
            val n = input.read(buffer)
            if (n < 0) break
            written += n
            if (written > rawSize) throw DownloadFailure("Steam 云存档大小校验失败")
            digest.update(buffer, 0, n)
            output.write(buffer, 0, n)
            progress(written)
        }
        if (zip != null && zip.nextEntry != null) throw DownloadFailure("Steam 云存档压缩包无效")
        if (written != rawSize || !digest.digest().contentEquals(expectedSha)) {
            throw DownloadFailure("Steam 云存档完整性校验失败")
        }
    }

    suspend fun download(client: SteamClient, root: File, progress: SteamProgress) =
        withContext(Dispatchers.IO) {
            var createdSave: File? = null
            try {
                progress.status("正在读取 Steam 云存档清单…")
                val unified = client.getHandler(SteamUnifiedMessages::class.java)
                    ?: throw DownloadFailure("Steam 云存档服务不可用")
                val cloud = unified.createService(Cloud::class.java)
                val manifest = withTimeout(30_000) {
                    cloud.getAppFileChangelist(
                        CCloud_GetAppFileChangelist_Request.newBuilder()
                            .setAppid(APP_ID).setSyncedChangeNumber(0).build()
                    ).await()
                }
                if (manifest.result != EResult.OK || manifest.body.isOnlyDelta) {
                    throw DownloadFailure("无法获取完整的 Steam 云存档列表")
                }
                data class Entry(val remote: String, val local: String, val size: Long, val sha: ByteArray)
                val entries = mutableListOf<Entry>()
                val names = mutableSetOf<String>()
                for (item in manifest.body.filesList) {
                    if (item.persistState.number != 0) continue
                    val prefix = if (item.hasPathPrefixIndex()) {
                        if (item.pathPrefixIndex < 0 || item.pathPrefixIndex >= manifest.body.pathPrefixesCount) {
                            throw DownloadFailure("Steam 云存档列表格式无效")
                        }
                        manifest.body.getPathPrefixes(item.pathPrefixIndex)
                    } else ""
                    val remote = remoteName(prefix, item.fileName)
                    val local = localName(remote) ?: continue
                    if (!names.add(local)) throw DownloadFailure("Steam 云存档存在重复槽位")
                    val size = item.rawFileSize.toLong() and 0xffffffffL
                    val sha = item.shaFile.toByteArray()
                    if (size !in 1..MAX_FILE || sha.size != 20) throw DownloadFailure("Steam 云存档信息无效")
                    entries.add(Entry(remote, local, size, sha))
                }
                val slots = entries.filter { it.local.endsWith(".dat") }.map { it.local.substringBefore('.') }.toSet()
                if (slots.isEmpty()) throw DownloadFailure("Steam 云端没有找到仙剑四存档")
                val selected = entries.filter { it.local.endsWith(".dat") || it.local.substringBefore('.') in slots }
                val total = selected.sumOf { it.size }
                if (!root.isDirectory) throw DownloadFailure("存档临时目录不存在")
                val save = File(root, "save")
                if (!save.mkdir()) throw DownloadFailure("无法新建存档临时目录")
                createdSave = save
                progress.downloading("正在下载 Steam 云存档", "正在确认云存档完整性…", total) { stats ->
                    for (entry in selected) {
                        ensureActive()
                        val response = withTimeout(30_000) {
                            cloud.clientFileDownload(
                                CCloud_ClientFileDownload_Request.newBuilder()
                                    .setAppid(APP_ID).setFilename(entry.remote).build()
                            ).await()
                        }
                        if (response.result != EResult.OK) throw DownloadFailure("获取 Steam 云存档下载信息失败")
                        val info = response.body
                        val rawSize = entry.size
                        val compressedSize = validateDownloadInfo(info, rawSize, entry.sha)
                        val url = URL("https", info.urlHost, info.urlPath)
                        if (url.host.isEmpty() || url.userInfo != null || url.protocol != "https") {
                            throw DownloadFailure("Steam 云存档下载地址无效")
                        }
                        val connection = url.openConnection() as HttpURLConnection
                        connection.instanceFollowRedirects = false
                        connection.connectTimeout = 30_000
                        connection.readTimeout = 30_000
                        try {
                            for (header in info.requestHeadersList) {
                                if (header.name.contains('\r') || header.name.contains('\n') ||
                                    header.value.contains('\r') || header.value.contains('\n')) {
                                    throw DownloadFailure("Steam 云存档下载信息无效")
                                }
                                connection.setRequestProperty(header.name, header.value)
                            }
                            if (connection.responseCode != HttpURLConnection.HTTP_OK) {
                                throw DownloadFailure("Steam 云存档下载失败")
                            }
                            val target = File(save, entry.local)
                            connection.inputStream.use { source ->
                                var previous = 0L
                                target.outputStream().use { output ->
                                    copyVerified(stats.network(source), output, compressedSize != rawSize, rawSize, entry.sha) {
                                        ensureActive()
                                        stats.advance(it - previous, true)
                                        previous = it
                                    }
                                }
                            }
                        } finally {
                            connection.disconnect()
                        }
                    }
                }
            } catch (_: TimeoutCancellationException) {
                createdSave?.deleteRecursively()
                throw IOException("Steam 云存档请求超时")
            } catch (failure: DownloadFailure) {
                createdSave?.deleteRecursively()
                throw IOException(failure.message)
            } catch (cancelled: CancellationException) {
                createdSave?.deleteRecursively()
                throw cancelled
            } catch (_: Exception) {
                createdSave?.deleteRecursively()
                throw IOException("Steam 云存档下载失败，请检查网络或稍后重试")
            }
        }
}
