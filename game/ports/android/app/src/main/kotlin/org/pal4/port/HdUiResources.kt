package org.pal4.port

import android.content.Context
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.LinkOption
import java.security.MessageDigest

/** A null plan means the entire managed UI matches the APK's pinned file index. */
internal class HdUiResources private constructor(
    val members: List<SteamPackage.Item>, val archive: File, private val conflicts: List<String>
) {
    var backup: File? = null
        private set

    // The importer never replaces existing files. Preserve only mismatching managed
    // files outside the transient download tree and restore them if import fails.
    fun <T> withBackup(destination: File, install: () -> T): T {
        if (conflicts.isEmpty()) return install()
        val root = destination.canonicalFile
        val dir = Files.createTempDirectory(root.parentFile!!.toPath(), "OpenPAL4-UI-backup-").toFile()
        backup = dir
        val moved = mutableListOf<Pair<File, File>>()
        try {
            for (name in conflicts) {
                val source = checkedFile(root, name)
                val saved = File(dir, name.removePrefix(SteamPackage.UI))
                Files.createDirectories(saved.parentFile!!.toPath())
                Files.move(source.toPath(), saved.toPath())
                moved.add(source to saved)
            }
            return install()
        } catch (failure: Throwable) {
            for ((source, saved) in moved.asReversed()) {
                try {
                    Files.move(saved.toPath(), source.toPath())
                } catch (error: IOException) {
                    failure.addSuppressed(error)
                }
            }
            throw failure
        }
    }

    companion object {
        suspend fun prepare(context: Context, destination: File, stage: File, progress: SteamProgress): HdUiResources? {
            val pin = JSONObject(context.assets.open("steam/hd-ui.json").bufferedReader().use { it.readText() })
            val version = pin.getString("version")
            require(Regex("[0-9]+\\.[0-9]+\\.[0-9]+").matches(version))
            val index = context.assets.open("steam/ui.tsv").use { it.readBytes() }
            require(SteamPackage.hex(MessageDigest.getInstance("SHA-256").digest(index)) == pin.getString("indexSha256")) {
                "高清界面清单校验失败"
            }
            return resolve(destination, SteamPackage.uiIndex(index), progress) {
                HdUiDownload.fetch(stage, "hd-ui-v$version", "OpenPAL4-HD-UI-$version.zip",
                    pin.getLong("size"), pin.getString("sha256"), progress)
            }
        }

        private fun checkedFile(root: File, name: String): File {
            val file = File(root, name)
            require(name.startsWith(SteamPackage.UI) && file.canonicalFile == file &&
                !Files.isSymbolicLink(file.toPath())) { "高清界面路径无效：$name" }
            return file
        }

        suspend fun resolve(destination: File, items: List<SteamPackage.Item>, progress: SteamProgress,
                            download: suspend () -> File): HdUiResources? {
            require(items.isNotEmpty() && !Files.isSymbolicLink(destination.toPath()))
            val root = destination.canonicalFile
            val ui = checkedFile(root, SteamPackage.UI)
            if (Files.notExists(ui.toPath(), LinkOption.NOFOLLOW_LINKS))
                return HdUiResources(items, download(), emptyList())
            require(ui.isDirectory) { "高清界面目录无效" }
            val conflicts = mutableListOf<String>()
            val meter = progress.meter("正在校验已有高清界面", "正在确认界面资源…")
            val hash = MessageDigest.getInstance("SHA-256")
            val buffer = ByteArray(128 * 1024)
            var missing = false
            for ((i, entry) in items.withIndex()) {
                currentCoroutineContext().ensureActive()
                val file = checkedFile(root, entry.name)
                if (Files.notExists(file.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                    missing = true
                } else {
                    if (!file.isFile) throw IOException("高清界面文件无效：" + entry.name)
                    val matches = file.length() == entry.size && file.inputStream().use { input ->
                        hash.reset()
                        while (true) {
                            currentCoroutineContext().ensureActive()
                            val n = input.read(buffer)
                            if (n < 0) break
                            hash.update(buffer, 0, n)
                        }
                        SteamPackage.hex(hash.digest()) == entry.digest
                    }
                    if (!matches) conflicts.add(entry.name)
                }
                meter(i + 1L, items.size.toLong())
            }
            if (!missing && conflicts.isEmpty()) {
                progress.status("高清界面校验通过，已跳过下载。")
                return null
            }
            return HdUiResources(items, download(), conflicts)
        }
    }
}
