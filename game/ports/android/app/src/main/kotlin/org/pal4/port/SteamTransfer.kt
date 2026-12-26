package org.pal4.port

import android.content.Context
import kotlinx.coroutines.*
import java.io.File
import java.io.IOException
import java.nio.file.Files

internal object SteamTransfer {
    private const val STAGE = ".openpal4-steam-681820"
    data class Request(val storage: String, val games: Boolean, val saves: Boolean, val overwrite: Boolean)

    // Cross-volume resume only considers scratch files. Installed data is checked on the selected volume.
    private fun previousStage(context: Context, storage: String, stage: File): File? {
        val other = if (storage == GameDataDirectory.SD) GameDataDirectory.INTERNAL else GameDataDirectory.SD
        return runCatching {
            val folder = File(GameDataDirectory.root(context, other).parentFile, STAGE)
            if (Files.isSymbolicLink(folder.toPath()) || !folder.isDirectory) null
            else folder.canonicalFile.takeUnless { it == stage.canonicalFile }
        }.getOrNull()
    }

    suspend fun run(
        context: Context, request: Request, login: SteamSession.Login, prompts: SteamSession.Prompts,
        diagnostics: SteamDiagnostics,
        update: (String, Int, SteamDownloadStats.Snapshot?) -> Unit, beginImport: suspend () -> Unit
    ): String {
        require(request.games || request.saves)
        require(!request.games || BuildConfig.STEAM_DATA)
        val destination = GameDataDirectory.root(context, request.storage)
        val progress = SteamProgress(update)
        val base = requireNotNull(destination.parentFile)
        val stage = File(base, STAGE)
        if (request.games && (Files.isSymbolicLink(stage.toPath()) || (!stage.mkdirs() && !stage.isDirectory)))
            throw IOException("无法创建 Steam 下载目录。")
        val trees = File(stage, SteamPackage.TREE_STAGE)
        if (request.games && !progress.cleanup(trees, "正在清理上次未完成的写入"))
            throw IOException("无法清理上次安装的暂存目录。")
        // The cloud snapshot is never reused, including after process death or a change of account.
        val cloud = File(base, ".openpal4-steam-cloud-681820")
        if (Files.isSymbolicLink(cloud.toPath()) || !progress.cleanup(cloud, "正在清理旧云存档缓存"))
            throw IOException("无法清理云存档临时目录。")
        var resources: SteamResourcePlan? = null
        var cloudError: String? = null
        val summary = mutableListOf<String>()
        var gameInstalled = false
        try {
            SteamSession.use(login, prompts) { client ->
                if (request.games) {
                    resources = SteamDepotDownload.download(client, stage, previousStage(context, request.storage, stage),
                        destination, SteamPackage.expected(context), progress, diagnostics)
                }
                if (request.saves) {
                    if (!cloud.mkdir()) throw IOException("无法创建云存档临时目录。")
                    try {
                        SteamCloudDownload.download(client, cloud, progress)
                    } catch (e: IOException) {
                        if (!request.games) throw e
                        cloudError = e.message ?: "云存档下载未完成。"
                    }
                }
            }
            // Fetch public assets only after the authorized Steam session has closed.
            val hd = if (request.games) HdUiResources.prepare(context, destination, stage, progress) else null
            currentCoroutineContext().ensureActive()
            // Once the native importer starts publishing, let it finish or roll back.
            if (resources?.skipInstall == false || hd != null || (request.saves && cloudError == null)) beginImport()
            if (request.games) {
                val plan = checkNotNull(resources)
                if (plan.skipInstall && hd == null) {
                    summary.add("游戏数据校验通过（${plan.names.size} 个文件），已跳过下载和安装。")
                } else {
                    val install = { SteamPackage.install(context, stage, destination, plan, false, progress, hd) }
                    if (hd == null) install() else hd.withBackup(destination, install)
                    summary.add("游戏数据已安装。")
                    if (hd == null) summary.add("已复用校验通过的高清界面。")
                    hd?.backup?.let { summary.add("旧界面文件已备份至 ${it.name}。") }
                }
                gameInstalled = true
            }
            if (request.saves && cloudError == null) {
                try {
                    val result = SteamPackage.install(context, cloud, destination, null,
                        !request.games && request.overwrite, progress)
                    summary.add("已导入 ${result.savedSlots} 个存档，跳过 ${result.skippedSlots} 个槽位。")
                } catch (e: Exception) {
                    if (!request.games) throw e
                    cloudError = "云存档导入未完成，请单独重试。"
                }
            }
            cloudError?.let { summary.add(it) }
        } finally {
            if (!progress.cleanup(cloud, "正在清理云存档缓存")) summary.add("云存档临时文件未清理完。")
            // Failed imports keep all verified Steam files for a retry, not a
            // second copy of the staged, uncommitted installation.
            if (request.games && !progress.cleanup(if (gameInstalled) stage else trees, "正在清理安装缓存"))
                summary.add("安装缓存未清理完。")
        }
        return summary.joinToString(" ")
    }
}
