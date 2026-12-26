package org.pal4.port

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.io.File
import java.io.IOException
import java.nio.file.FileVisitResult
import java.nio.file.Files
import java.nio.file.Path
import java.nio.file.SimpleFileVisitor
import java.nio.file.attribute.BasicFileAttributes

/** No byte counter can declare a transaction complete. Only the activity does that. */
internal class SteamProgress(private val emit: (String, Int, SteamDownloadStats.Snapshot?) -> Unit) {
    fun status(label: String) = emit(label, -1, null)

    suspend fun downloading(label: String, finishing: String, total: Long,
                            transfer: suspend (SteamDownloadStats) -> Unit) = coroutineScope {
        val stats = SteamDownloadStats(total)
        fun publish() {
            val snapshot = stats.snapshot()
            emit(label, snapshot.percent, snapshot)
        }
        publish()
        // Keep sampling through blocked reads, even when every CDN worker is occupied.
        val ticker = launch(Dispatchers.Default) {
            while (true) {
                delay(500)
                publish()
            }
        }
        try {
            transfer(stats)
        } finally {
            ticker.cancelAndJoin()
        }
        status(finishing)
    }

    fun meter(label: String, finishing: String, files: (() -> String)? = null): (Long, Long) -> Unit {
        status(label)
        var last = -1
        var lastTime = System.nanoTime()
        return { done, total ->
            val percent = when {
                total <= 0 -> -1
                done >= total -> 100
                else -> (100L * done / total).coerceIn(0, 99).toInt()
            }
            val now = System.nanoTime()
            if (percent != last || (files != null && percent < 100 && now - lastTime >= 500_000_000)) {
                last = percent
                lastTime = now
                if (percent == 100) status(finishing)
                else emit(label + (files?.invoke() ?: ""), percent, null)
            }
        }
    }

    private var lastMove = 0L
    fun publishing(saves: Boolean, done: Int, total: Int) {
        val now = System.nanoTime()
        if (done != 0 && done != total && now - lastMove < 200_000_000) return
        lastMove = now
        val label = if (saves) "正在安装存档" else "正在安装游戏资源"
        if (done == total) status("正在完成写入…")
        else emit("$label  $done / $total", done * 100 / total, null)
    }

    // Walk only app-owned download scratch space, without following symlinks.
    // File count is real; do not perform a second traversal to estimate a percentage.
    fun cleanup(root: File, label: String): Boolean {
        if (!root.exists()) return true
        status(label)
        var count = 0
        var last = System.nanoTime()
        return try {
            Files.walkFileTree(root.toPath(), object : SimpleFileVisitor<Path>() {
                override fun visitFile(file: Path, attrs: BasicFileAttributes): FileVisitResult {
                    Files.delete(file)
                    ++count
                    val now = System.nanoTime()
                    if (now - last >= 300_000_000) {
                        status("$label · 已清理 $count 个文件")
                        last = now
                    }
                    return FileVisitResult.CONTINUE
                }

                override fun postVisitDirectory(dir: Path, failure: IOException?): FileVisitResult {
                    if (failure != null) throw failure
                    Files.delete(dir)
                    return FileVisitResult.CONTINUE
                }
            })
            true
        } catch (_: IOException) {
            false
        } catch (_: SecurityException) {
            false
        }
    }
}
