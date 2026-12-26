package org.pal4.port

import `in`.dragonbra.javasteam.enums.EDepotFileFlag
import `in`.dragonbra.javasteam.enums.EResult
import `in`.dragonbra.javasteam.steam.cdn.DepotChunk
import `in`.dragonbra.javasteam.steam.cdn.Server
import `in`.dragonbra.javasteam.steam.handlers.steamapps.PICSRequest
import `in`.dragonbra.javasteam.steam.handlers.steamapps.SteamApps
import `in`.dragonbra.javasteam.steam.handlers.steamcontent.SteamContent
import `in`.dragonbra.javasteam.steam.steamclient.SteamClient
import `in`.dragonbra.javasteam.types.ChunkData
import `in`.dragonbra.javasteam.types.DepotManifest
import `in`.dragonbra.javasteam.types.FileData
import `in`.dragonbra.javasteam.util.Strings
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.pal4.port.SteamDiagnostics.Issue
import org.pal4.port.SteamDiagnostics.Stage
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.security.MessageDigest
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger
import java.util.zip.ZipInputStream

/** Obtain the current authorized manifest before inspecting installed files or partial downloads. */
internal object SteamDepotDownload {
    private const val APP = 681820
    const val DEPOT = 681821
    private const val WORKERS = 3

    suspend fun download(client: SteamClient, root: File, other: File?, destination: File,
                         cpks: Map<String, String>, progress: SteamProgress,
                         diagnostics: SteamDiagnostics): SteamResourcePlan {
        progress.status("正在获取 Steam 游戏授权和资源清单…")
        // JavaSteam keeps a large LZMA window per decoder thread. Bound its lifetime and count.
        return Executors.newFixedThreadPool(WORKERS).asCoroutineDispatcher().use { dispatcher ->
            withContext(dispatcher) {
                val apps = client.getHandler<SteamApps>() ?: throw IOException("Steam 应用服务不可用")
                val content = client.getHandler<SteamContent>() ?: throw IOException("Steam 内容服务不可用")
                val license = diagnostics.retry(Stage.LICENSE) {
                    apps.getDepotDecryptionKey(DEPOT, APP).await()
                }
                if (license.result != EResult.OK || license.depotID != DEPOT || license.depotKey.size != 32) {
                    diagnostics.record(Stage.LICENSE, issue = Issue.AUTH)
                    license.depotKey.fill(0)
                    throw IOException("Steam 未授予下载权限，请确认当前账号拥有《仙剑奇侠传四》")
                }
                try {
                    val gid = diagnostics.retry(Stage.VERSION) {
                        val token = apps.picsGetAccessTokens(APP).await().appTokens[APP] ?: 0L
                        val info = apps.picsGetProductInfo(PICSRequest(APP, token)).await()
                        val app = info.results.firstNotNullOf { it.apps[APP] }
                        val branch = app.keyValues["depots"][DEPOT.toString()]["manifests"]["public"]
                        (branch["gid"].value ?: branch.value)!!.toULong().also { check(it != 0uL) }
                    }
                    val hosts = diagnostics.retry(Stage.SERVERS) {
                        content.getServersForSteamPipe(parentScope = this).await()
                            .filter { !it.useAsProxy && it.type in setOf("CDN", "SteamCache") &&
                                (it.allowedAppIds.isEmpty() || APP in it.allowedAppIds) }
                            .sortedWith(compareByDescending<Server> {
                                it.protocol == Server.ConnectionProtocol.HTTPS
                            }.thenBy { it.weightedLoad })
                            .mapNotNull { it.vHost?.takeIf(String::isNotBlank) ?: it.host }
                            .filter { it.isNotBlank() }.distinct().take(6).also { check(it.isNotEmpty()) }
                    }
                    val cdn = SteamCdn(hosts, diagnostics, SteamCdnHttp(client.configuration.httpClient)::request,
                        access = {
                            coroutineScope {
                                content.getManifestRequestCode(DEPOT, APP, gid.toLong(), "public", parentScope = this)
                                    .await().toULong()
                            }
                        },
                        authorize = { host ->
                            coroutineScope {
                                val auth = content.getCDNAuthToken(APP, DEPOT, host, parentScope = this).await()
                                if (auth.result != EResult.OK) throw SteamCdnFailure(Issue.AUTH)
                                auth.token
                            }
                        }, status = progress::status)
                    val files = cdn.manifest(gid) { zip ->
                        val manifest = readManifest(zip, gid, license.depotKey)
                        validate(Issue.PARSE) { selectResources(manifest) }
                    }
                    SteamResourcePlan.prepare(destination, files, cpks, progress,
                        ready = { UserDataPackage.readinessError(destination.toPath()).isEmpty() }
                    ) { missing ->
                        try {
                            progress.downloading("正在下载并核验游戏数据", "正在确认下载结果…",
                                missing.values.sumOf { it.totalSize }) { stats ->
                                transfer(root.canonicalFile, other, missing, cdn, license.depotKey, stats)
                            }
                        } catch (e: IOException) {
                            if (e is DownloadFailure || e is SteamCdnFailure) throw e
                            throw IOException("写入 Steam 资源失败，请检查存储空间和目录权限")
                        }
                    }
                } finally {
                    license.depotKey.fill(0)
                }
            }
        }
    }

    private class DownloadFailure(message: String) : IOException(message)

    internal fun readManifest(zip: ByteArray, gid: ULong, key: ByteArray): DepotManifest {
        val bytes = validate(Issue.ZIP) {
            ZipInputStream(zip.inputStream()).use {
                check(it.nextEntry?.isDirectory == false)
                it.readSteamBounded(SteamCdn.MAX_MANIFEST)
            }
        }
        val manifest = validate(Issue.PARSE) { DepotManifest.deserialize(bytes) }
        if (manifest.depotID != DEPOT || manifest.manifestGID.toULong() != gid)
            throw SteamCdnFailure(Issue.MISMATCH)
        validate(Issue.DECRYPT) { check(!manifest.filenamesEncrypted || manifest.decryptFilenames(key)) }
        return manifest
    }

    private inline fun <T> validate(issue: Issue, decode: () -> T): T = try {
        decode()
    } catch (e: SteamCdnFailure) {
        throw e
    } catch (_: Exception) {
        throw SteamCdnFailure(issue)
    }

    internal fun selectResources(manifest: DepotManifest): Map<String, FileData> {
        val files = manifest.files.filterNot { EDepotFileFlag.Directory in it.flags }
        val result = GameResourceCatalog.select(files, { it.fileName }) {
            it.linkTarget.isNullOrEmpty() && EDepotFileFlag.Symlink !in it.flags
        }
        fun invalid(): Nothing = throw IOException("Steam 游戏资源分块清单无效")
        for (file in result.values) {
            if (file.fileHash.size != 20 || file.totalSize !in 1L..Int.MAX_VALUE.toLong()) invalid()
            file.chunks.sortBy { it.offset }
            var offset = 0L
            for (chunk in file.chunks) {
                if (chunk.offset != offset || chunk.chunkID?.size != 20 ||
                    chunk.compressedLength !in 1..2097152 || chunk.uncompressedLength !in 1..1048576
                ) invalid()
                offset += chunk.uncompressedLength
            }
            if (offset != file.totalSize) invalid()
        }
        return result
    }

    private suspend fun transfer(
        root: File, other: File?, files: Map<String, FileData>, cdn: SteamCdn,
        key: ByteArray, stats: SteamDownloadStats,
    ) = coroutineScope {
        val cache = SteamDownloadCache(root, other, files.values)
        val queue = files.entries.sortedByDescending { it.value.totalSize }
        val index = AtomicInteger()
        repeat(WORKERS) {
            launch {
                while (true) {
                    currentCoroutineContext().ensureActive()
                    val (path, file) = queue.getOrNull(index.getAndIncrement()) ?: break
                    val target = File(root, path)
                    if (target.canonicalFile != target || Files.isSymbolicLink(target.toPath())) {
                        throw DownloadFailure("Steam 临时目录存在不安全的路径")
                    }
                    if (target.isFile && target.length() == file.totalSize && matches(target, file.fileHash)) {
                        stats.advance(file.totalSize, false)
                        continue
                    }
                    Files.createDirectories(target.parentFile!!.toPath())
                    cache.receive(path, file, stats::advance) { info ->
                        val id = Strings.toHex(info.chunkID!!).lowercase()
                        cdn.chunk(id, info.compressedLength, stats) { bytes -> decodeChunk(info, bytes, key) }
                    }
                }
            }
        }
    }

    private suspend fun matches(file: File, expected: ByteArray): Boolean {
        val digest = MessageDigest.getInstance("SHA-1")
        file.inputStream().use { input ->
            val buffer = ByteArray(65536)
            while (true) {
                currentCoroutineContext().ensureActive()
                val n = input.read(buffer)
                if (n < 0) break
                digest.update(buffer, 0, n)
            }
        }
        return digest.digest().contentEquals(expected)
    }

    private fun decodeChunk(info: ChunkData, data: ByteArray, key: ByteArray) =
        validate(Issue.CHUNK_INVALID) {
            check(data.size == info.compressedLength)
            val plain = ByteArray(info.uncompressedLength)
            check(DepotChunk.process(info, data, plain, key) == plain.size)
            check(MessageDigest.getInstance("SHA-1").digest(plain).contentEquals(info.chunkID))
            plain
        }
}
