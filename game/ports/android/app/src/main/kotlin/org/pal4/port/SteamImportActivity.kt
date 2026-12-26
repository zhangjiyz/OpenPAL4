package org.pal4.port

import android.app.Activity
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Color
import android.os.Bundle
import android.text.format.Formatter
import android.view.WindowManager
import com.google.zxing.BarcodeFormat
import com.google.zxing.qrcode.QRCodeWriter
import `in`.dragonbra.javasteam.steam.authentication.AuthSessionDetails
import kotlinx.coroutines.*
import java.io.IOException
import java.util.concurrent.CompletableFuture
import org.pal4.port.SteamImportView.Phase

/** Non-exported. Credentials and the JavaSteam security provider stay in the :steam process. */
class SteamImportActivity : Activity(), SteamSession.Prompts, SteamImportView.Actions {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val storage by lazy { GameDataDirectory.selectedLocation(this, intent.getStringExtra("storage")) }
    private val store by lazy { SteamLoginStore(applicationContext) }
    private var saved: SteamLoginStore.Login? = null
    private var job: Job? = null
    private var installing = false
    private var guard: CompletableFuture<String>? = null
    private lateinit var ui: SteamImportView
    @Volatile private var saveWarning = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        ui = SteamImportView(this, storage, intent.getBooleanExtra("savesOnly", false),
            intent.getBooleanExtra("include", false), intent.getIntExtra("themeMode", 0), this)
        setContentView(ui)
        AndroidLauncherView.enterFullscreen(window)
        scope.launch {
            val free = withContext(Dispatchers.IO) { GameDataDirectory.availableBytes(applicationContext, storage) }
            ui.showSpace(if (free < 0) "不可用" else "可用 " + Formatter.formatShortFileSize(this@SteamImportActivity, free))
        }
        showLogin()
    }

    private fun showLogin(note: String = "", report: String? = null) {
        scope.launch {
            saved = withContext(Dispatchers.IO) { store.load() }
            ui.login(saved?.account, note, report)
        }
    }

    override fun forget() {
        if (job != null) return
        ui.lock(true)
        ui.progress(Phase.AUTH, "正在清除本机登录信息…", -1)
        scope.launch {
            try {
                withContext(Dispatchers.IO) { store.clear() }
                saved = null
                ui.login(null)
            } catch (_: IOException) {
                ui.login(saved?.account, "无法清除本机登录信息，请重试。")
            }
        }
    }

    override fun start(scan: Boolean, account: String, password: String, remember: Boolean) {
        if (job != null) return
        val request = ui.request() ?: return
        val details = AuthSessionDetails()
        if (!scan && saved == null) {
            details.username = account
            details.password = password
        }
        val login = SteamSession.Login(details, if (remember || saved != null) store else null, saved)
        val diagnostics = SteamDiagnostics()
        saveWarning = false
        ui.lock(true)
        ui.progress(Phase.AUTH, "正在连接 Steam…", -1)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        job = scope.launch(start = CoroutineStart.LAZY) {
            var failure: String? = null
            var report: String? = null
            try {
                val result = withContext(Dispatchers.IO) {
                    SteamTransfer.run(applicationContext, request, login, this@SteamImportActivity, diagnostics, ::progress) {
                        withContext(Dispatchers.Main) {
                            installing = true
                            ui.progress(Phase.INSTALL, "正在准备导入…", -1)
                        }
                    }
                }
                val summary = result + warning()
                setResult(RESULT_OK, Intent().putExtra("summary", summary).putExtra("resources", request.games))
                ui.result(summary)
            } catch (_: CancellationException) {
                failure = "已取消。"
            } catch (e: Exception) {
                // Never surface arbitrary library exceptions, URLs or Steam credentials.
                val reason = e.message.orEmpty()
                failure = if ((e is IOException || e is IllegalArgumentException) &&
                    reason.any { it in '一'..'龥' } && !reason.contains("://")) reason.take(210)
                    else "Steam 操作未完成，请检查网络和账号后重试（${e.javaClass.simpleName}）。"
                report = runCatching { diagnostics.report() }.getOrNull()
            } finally {
                details.password = null; details.username = null
                window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                guard?.cancel(false); guard = null
                installing = false
                job = null
                if (failure != null && !isDestroyed && !isFinishing) showLogin(failure + warning(), report)
            }
        }
        job?.start()
    }

    override fun rememberFailed() { saveWarning = true }

    private fun warning() = if (saveWarning) " 未能安全保存登录信息，下次请重新登录。" else ""

    private fun active() = job?.isActive == true && !isDestroyed && !isFinishing

    private fun progress(title: String, percent: Int, stats: SteamDownloadStats.Snapshot?) = runOnUiThread {
        if (active()) ui.progress(if (installing) Phase.INSTALL else Phase.DOWNLOAD, title, percent, stats)
    }

    override fun status(message: String) = runOnUiThread {
        if (active()) ui.progress(Phase.AUTH, message, -1)
    }

    override fun qr(url: String) = runOnUiThread {
        if (!active()) return@runOnUiThread
        val grid = QRCodeWriter().encode(url, BarcodeFormat.QR_CODE, 512, 512)
        val pixels = IntArray(grid.width * grid.height) { i ->
            if (grid[i % grid.width, i / grid.width]) Color.BLACK else Color.WHITE
        }
        ui.qr(Bitmap.createBitmap(pixels, grid.width, grid.height, Bitmap.Config.ARGB_8888))
    }

    override fun getEmailCode(email: String?, previousCodeWasIncorrect: Boolean) = code(true, previousCodeWasIncorrect)
    override fun getDeviceCode(previousCodeWasIncorrect: Boolean) = code(false, previousCodeWasIncorrect)
    override fun acceptDeviceConfirmation(): CompletableFuture<Boolean> {
        status("请在 Steam 手机应用中核对并确认 OpenPAL4 Android 登录。")
        return CompletableFuture.completedFuture(true)
    }

    private fun code(email: Boolean, retry: Boolean): CompletableFuture<String> {
        val reply = CompletableFuture<String>()
        runOnUiThread {
            if (!active()) { reply.cancel(false); return@runOnUiThread }
            guard = reply
            ui.verification(email, retry) { value ->
                if (active() && guard === reply && !reply.isDone) {
                    guard = null
                    ui.progress(Phase.AUTH, "正在验证登录…", -1)
                    reply.complete(value)
                }
            }
        }
        return reply
    }

    override fun leave() {
        if (installing) return
        val pending = job ?: return finish()
        ui.progress(Phase.AUTH, "正在取消…", -1)
        pending.cancel()
    }

    @Deprecated("System back button")
    override fun onBackPressed() = leave()

    override fun onDestroy() {
        scope.cancel()
        guard?.cancel(false)
        saved = null
        ui.clearSecret()
        super.onDestroy()
    }
}
