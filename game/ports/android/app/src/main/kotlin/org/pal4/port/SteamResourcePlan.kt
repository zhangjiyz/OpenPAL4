package org.pal4.port

import `in`.dragonbra.javasteam.types.FileData
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.LinkOption
import java.security.MessageDigest

/** Only names selected from this session's authorized manifest can be reused.
 * Installed files are read-only sources, never disposable download-cache entries. */
internal class SteamResourcePlan(
    val names: Set<String>, val installed: Set<String>, val skipInstall: Boolean
) {
    companion object {
        suspend fun prepare(
            destination: File, files: Map<String, FileData>, cpks: Map<String, String>,
            progress: SteamProgress, ready: () -> Boolean,
            download: suspend (Map<String, FileData>) -> Unit
        ): SteamResourcePlan {
            val names = files.keys.toSet()
            GameResourceCatalog.checkStockPaths(names, cpks.keys)
            val installed = mutableSetOf<String>()
            val root = destination.canonicalFile
            val data = File(root, "gamedata")
            if (Files.isSymbolicLink(destination.toPath()) || Files.isSymbolicLink(data.toPath()))
                throw IOException("游戏资源目录不能是符号链接。")
            if (data.isDirectory) {
                var checked = 0
                val update = progress.meter("正在校验已安装的游戏数据", "正在确认校验结果…") {
                    "  $checked / ${names.size} 个文件"
                }
                val total = files.values.sumOf { it.totalSize }
                val buffer = ByteArray(256 * 1024)
                val sha1 = MessageDigest.getInstance("SHA-1")
                val sha256 = MessageDigest.getInstance("SHA-256")
                var done = 0L
                for ((name, entry) in files) {
                    currentCoroutineContext().ensureActive()
                    val target = File(root, name)
                    if (!name.startsWith("gamedata/") || target.canonicalFile != target ||
                        Files.isSymbolicLink(target.toPath())) throw IOException("已安装的资源路径异常：$name")
                    if (!Files.notExists(target.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                        fun conflict(): Nothing = throw IOException("已有文件与 Steam 原版不同，未覆盖。请先移走该文件后重试：$name")
                        if (!target.isFile || target.length() != entry.totalSize) conflict()
                        val cpk = cpks[name.lowercase()]
                        target.inputStream().use { input ->
                            var count = 0L
                            while (true) {
                                currentCoroutineContext().ensureActive()
                                val n = input.read(buffer)
                                if (n < 0) break
                                count += n
                                if (count > entry.totalSize) conflict()
                                sha1.update(buffer, 0, n)
                                if (cpk != null) sha256.update(buffer, 0, n)
                                update(done + count, total)
                            }
                            if (count != entry.totalSize || !sha1.digest().contentEquals(entry.fileHash)) conflict()
                            if (cpk != null && SteamPackage.hex(sha256.digest()) != cpk) conflict()
                        }
                        installed.add(name)
                    }
                    checked++
                    done += entry.totalSize
                    update(done, total)
                }
            }
            val missing = files.filterKeys { it !in installed }
            if (missing.isNotEmpty()) download(missing)
            return SteamResourcePlan(names, installed, missing.isEmpty() && ready())
        }
    }
}
