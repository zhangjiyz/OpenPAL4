package org.pal4.port

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.graphics.drawable.StateListDrawable
import android.os.Build
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.WindowInsets
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.*

/** The left pane is the request. Only the right pane changes during a session. */
internal class SteamImportView(
    private val host: Activity, private val storage: String, private val only: Boolean,
    include: Boolean, mode: Int, private val actions: Actions
) : LinearLayout(host) {
    interface Actions {
        fun start(scan: Boolean, account: String, password: String, remember: Boolean)
        fun forget()
        fun leave()
    }

    enum class Phase(val title: String) { AUTH("登录验证"), DOWNLOAD("校验与下载"), INSTALL("导入") }

    private val p = LauncherUi.palette(mode,
        resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK == Configuration.UI_MODE_NIGHT_NO)
    private fun dp(n: Int) = (n * resources.displayMetrics.density + 0.5f).toInt()
    private fun box(color: Int, edge: Int, radius: Int = 12) = GradientDrawable().apply {
        setColor(color); cornerRadius = dp(radius).toFloat(); setStroke(dp(1), edge)
    }
    private fun surface(fill: Int, stroke: Int) = StateListDrawable().apply {
        addState(intArrayOf(android.R.attr.state_focused), box(fill, p.ACCENT))
        addState(intArrayOf(), box(fill, stroke))
    }
    private fun label(value: String, size: Float = 14f, color: Int = p.TEXT, bold: Boolean = false) =
        TextView(host).apply {
            text = value; textSize = size; setTextColor(color)
            if (bold) typeface = Typeface.DEFAULT_BOLD
            setLineSpacing(dp(2).toFloat(), 1f)
        }
    private fun title(value: String) = label(value, 19f, p.TEXT, true)
    private fun button(value: String, primary: Boolean = false, click: () -> Unit) = Button(host).apply {
        text = value; isAllCaps = false; textSize = 15f; minHeight = dp(44)
        setPadding(dp(10), dp(4), dp(10), dp(4))
        setTextColor(if (primary) p.ON_PRIMARY else p.TEXT)
        background = RippleDrawable(ColorStateList.valueOf((p.ACCENT and 0xffffff) or 0x30000000),
            surface(if (primary) p.PRIMARY else p.PANEL, if (primary) p.PRIMARY else p.BORDER), null)
        stateListAnimator = null
        setOnClickListener { click() }
    }
    private fun choice(value: String, selected: Boolean) = CheckBox(host).apply {
        text = value; textSize = 15f; setTextColor(p.TEXT); minHeight = dp(42)
        isChecked = selected; isSaveEnabled = false
        buttonTintList = ColorStateList(arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
            intArrayOf(p.ACCENT, p.MUTED))
    }
    private fun field(hintText: String, secret: Boolean) = EditText(host).apply {
        hint = hintText; textSize = 15f; isSingleLine = true
        setPadding(dp(12), dp(5), dp(12), dp(5)); minHeight = dp(44)
        inputType = InputType.TYPE_CLASS_TEXT or if (secret) InputType.TYPE_TEXT_VARIATION_PASSWORD
            else InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or if (secret) EditorInfo.IME_ACTION_DONE else EditorInfo.IME_ACTION_NEXT
        isSaveEnabled = false; importantForAutofill = IMPORTANT_FOR_AUTOFILL_NO
        setTextColor(p.TEXT); setHintTextColor(p.MUTED)
        background = surface(p.BACKGROUND, p.BORDER)
    }
    private fun LinearLayout.row(view: View, gap: Int = 0, height: Int = WRAP_CONTENT) {
        addView(view, LayoutParams(MATCH_PARENT, height).apply { topMargin = dp(gap) })
    }
    private val left = LinearLayout(host).apply { orientation = VERTICAL }
    private val right = LinearLayout(host).apply { orientation = VERTICAL }
    private val page = ScrollView(host)
    private val location = label(GameDataDirectory.label(storage), 14f, p.ACCENT, true)
    private val games = if (only || !BuildConfig.STEAM_DATA) null else choice("游戏数据", true)
    private val saves = choice("Steam 云存档", only || include)
    private val overwrite = choice("覆盖手机同编号存档（先备份）", false)
    private val help = label("", 13f, p.MUTED)
    private val back = button("返回启动器") { actions.leave() }
    private var current: Phase? = null
    private lateinit var meter: ProgressBar
    private lateinit var detail: TextView
    private lateinit var amount: TextView
    private lateinit var amountRow: LinearLayout
    private lateinit var sizeInfo: LinearLayout
    private lateinit var sizes: TextView
    private lateinit var rates: LinearLayout
    private lateinit var speed: TextView
    private lateinit var eta: TextView
    private var secretField: EditText? = null
    private val selectedGames get() = games?.isChecked == true
    private val selectedSaves get() = only || saves.isChecked

    init {
        setBackgroundColor(p.BACKGROUND)
        setPadding(dp(16), dp(12), dp(16), dp(12))
        setOnApplyWindowInsetsListener { _, insets ->
            val cutout = if (Build.VERSION.SDK_INT >= 28) insets.displayCutout else null
            val ime = if (Build.VERSION.SDK_INT >= 30) insets.getInsets(WindowInsets.Type.ime()).bottom else 0
            setPadding(dp(16) + (cutout?.safeInsetLeft ?: 0), dp(12),
                dp(16) + (cutout?.safeInsetRight ?: 0), dp(12) + ime)
            insets
        }
        fun pane(scroll: ScrollView, content: LinearLayout, card: Boolean) {
            scroll.isFillViewport = true
            content.gravity = Gravity.CENTER_VERTICAL
            content.setPadding(dp(16), dp(10), dp(16), dp(10))
            scroll.addView(content, FrameLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))
            if (card) scroll.background = box(p.PANEL, p.BORDER, 18)
            addView(scroll, LayoutParams(0, MATCH_PARENT, 1f))
        }
        pane(ScrollView(host), left, false)
        pane(page, right, true)
        left.row(title("从 Steam 下载"))
        left.row(location, 6)
        games?.let { left.row(it, 8) }
        if (only) left.row(label("Steam 云存档", 16f, p.TEXT, true), 16)
        else left.row(saves)
        left.row(overwrite)
        left.row(help, 6)
        left.row(back, 14)
        listOfNotNull(games, saves, overwrite).forEach {
            it.setOnCheckedChangeListener { _, _ -> choicesChanged() }
        }
        choicesChanged()
    }

    fun showSpace(space: String) {
        location.text = "下载到：" + GameDataDirectory.label(storage) + "  ·  " + space
    }

    private fun choicesChanged() {
        val canReplace = selectedSaves && !selectedGames
        overwrite.visibility = if (canReplace) VISIBLE else GONE
        if (!canReplace) overwrite.isChecked = false
        help.text = when {
            selectedGames -> "首次下载约 3 GB，建议预留 7 GB。已安装的数据校验通过后跳过下载。" +
                if (selectedSaves) "\n跳过手机已有存档；仅选云存档时可覆盖。" else ""
            selectedSaves && overwrite.isChecked -> "将覆盖手机同编号存档，先备份原档和预览图。不会修改云端存档。"
            selectedSaves -> "只读取云端存档，默认跳过手机已有的同编号存档。"
            else -> "请至少选择一项。"
        }
    }

    fun request(): SteamTransfer.Request? {
        if (!selectedGames && !selectedSaves) return null
        return SteamTransfer.Request(storage, selectedGames, selectedSaves,
            selectedSaves && !selectedGames && overwrite.isChecked)
    }

    fun lock(busy: Boolean, finished: Boolean = false) {
        listOfNotNull(games, saves, overwrite).forEach { it.isEnabled = !busy && !finished }
        back.isEnabled = !busy
        back.alpha = if (busy) 0.45f else 1f
    }

    fun clearSecret() { secretField?.text?.clear(); secretField = null }

    private fun reset() {
        clearSecret()
        current = null
        right.removeAllViews()
        page.scrollTo(0, 0)
    }

    private fun dismissKeyboard() {
        host.getSystemService(InputMethodManager::class.java).hideSoftInputFromWindow(windowToken, 0)
    }

    fun login(account: String?, note: String = "", report: String? = null) {
        reset()
        lock(false)
        right.row(title(if (account == null) "登录自己的 Steam 账号" else "使用已记住的账号"))
        val error = label(note, 13f, p.WARNING)
        error.visibility = if (note.isEmpty()) GONE else VISIBLE
        right.row(error, 6)
        if (!report.isNullOrBlank()) {
            val details = label(report, 13f, p.TEXT).apply {
                setTextIsSelectable(true)
                visibility = GONE
                setPadding(dp(10), dp(8), dp(10), dp(8))
                background = box(p.BACKGROUND, p.BORDER)
            }
            lateinit var toggle: Button
            fun expand(show: Boolean) {
                details.visibility = if (show) VISIBLE else GONE
                toggle.text = if (show) "收起诊断日志" else "查看诊断日志"
            }
            toggle = button("查看诊断日志") { expand(details.visibility != VISIBLE) }
            val copy = button("复制诊断日志") {
                try {
                    host.getSystemService(ClipboardManager::class.java)
                        .setPrimaryClip(ClipData.newPlainText("Steam 诊断日志", report))
                    if (Build.VERSION.SDK_INT < 33)
                        Toast.makeText(host, "诊断日志已复制", Toast.LENGTH_SHORT).show()
                } catch (_: SecurityException) {
                    expand(true)
                    Toast.makeText(host, "无法访问剪贴板，请长按日志复制。", Toast.LENGTH_SHORT).show()
                }
            }
            right.row(LinearLayout(host).apply {
                addView(toggle, LayoutParams(0, WRAP_CONTENT, 1f))
                addView(copy, LayoutParams(0, WRAP_CONTENT, 1f).apply { leftMargin = dp(8) })
            }, 8)
            right.row(details, 6)
        }
        if (account != null) {
            right.row(label(account.take(2) + "••••", 20f, p.ACCENT, true), 16)
            right.row(label("只在本机使用已保存的登录凭据。若 Steam 要求验证，请重新登录。", 14f, p.MUTED), 8)
            right.row(button("继续下载", true) { actions.start(false, "", "", true) }, 18)
            right.row(button("忘记账号") { actions.forget() }, 8)
            return
        }
        val name = field("Steam 登录名（非昵称）", false)
        val password = field("密码", true)
        secretField = password
        val remember = choice("记住登录（免输密码）", false)
        fun submit(scan: Boolean) {
            if (!scan && (name.text.isBlank() || password.text.isEmpty())) {
                error.text = "请输入登录名和密码。"; error.visibility = VISIBLE
                return
            }
            if (request() == null) { choicesChanged(); return }
            val user = if (scan) "" else name.text.toString().trim()
            val secret = if (scan) "" else password.text.toString()
            dismissKeyboard()
            password.text.clear(); name.text.clear()
            actions.start(scan, user, secret, remember.isChecked)
        }
        password.setOnEditorActionListener { _, action, _ ->
            (action == EditorInfo.IME_ACTION_DONE).also { if (it) submit(false) }
        }
        right.row(name, 10)
        right.row(password, 7)
        right.row(remember)
        right.row(button("登录并下载", true) { submit(false) })
        right.row(button("改用另一台设备扫码") { submit(true) }, 7)
        right.row(label("非官方客户端。记住登录只保存加密凭据，不存密码。", 12f, p.MUTED), 7)
    }

    fun verification(email: Boolean, retry: Boolean, send: (String) -> Unit) {
        reset()
        right.row(title(if (email) "Steam 邮箱验证码" else "Steam 手机令牌"))
        right.row(label(if (retry) "验证码不正确，请重新输入。" else
            if (email) "请输入 Steam 发到邮箱的验证码。" else "请输入 Steam 手机应用中的验证码。",
            14f, if (retry) p.WARNING else p.MUTED), 10)
        val code = field("验证码", true)
        secretField = code
        fun confirm() {
            val value = code.text.toString().trim().uppercase()
            if (value.isBlank()) return
            dismissKeyboard()
            code.text.clear()
            send(value)
        }
        code.setOnEditorActionListener { _, action, _ ->
            (action == EditorInfo.IME_ACTION_DONE).also { if (it) confirm() }
        }
        right.row(code, 18)
        right.row(button("确认登录", true) { confirm() }, 12)
        right.row(cancel(), 8)
        code.requestFocus()
    }

    fun qr(image: Bitmap) {
        reset()
        right.row(title("扫码登录"))
        right.row(ImageView(host).apply {
            setImageBitmap(image); contentDescription = "Steam 登录二维码"
        }, 5, dp(168))
        right.row(label("用 Steam 手机令牌扫码，核对设备 OpenPAL4 Android 后确认。", 13f, p.MUTED), 5)
        right.row(cancel(), 8)
    }

    private fun cancel() = button("取消操作") { actions.leave() }

    private fun stat(caption: String, align: Int, value: TextView) = LinearLayout(host).apply {
        orientation = VERTICAL
        addView(label(caption, 12f, p.MUTED).apply { gravity = align })
        addView(value.apply { gravity = align })
    }

    fun progress(phase: Phase, message: String, percent: Int, stats: SteamDownloadStats.Snapshot? = null) {
        if (current != phase) {
            reset()
            current = phase
            val steps = LinearLayout(host)
            Phase.entries.forEach { step ->
                val active = step == phase
                steps.addView(label(step.title, 13f, if (active) p.ACCENT else p.MUTED, active).apply {
                    gravity = Gravity.CENTER
                    if (active) background = box(p.BACKGROUND, p.ACCENT)
                }, LayoutParams(0, dp(34), 1f))
            }
            right.row(steps)
            amount = label("", 34f, p.ACCENT, true)
            sizes = label("", 15f, p.TEXT, true)
            sizeInfo = stat("已下载 / 总大小", Gravity.END, sizes)
            amountRow = LinearLayout(host).apply {
                gravity = Gravity.CENTER_VERTICAL
                addView(amount)
                addView(sizeInfo, LayoutParams(0, WRAP_CONTENT, 1f).apply { marginStart = dp(12) })
            }
            right.row(amountRow, 14)
            detail = label("", 16f, p.TEXT, true)
            right.row(detail, 14)
            meter = ProgressBar(host, null, android.R.attr.progressBarStyleHorizontal).apply {
                max = 100
                progressTintList = ColorStateList.valueOf(p.ACCENT)
                progressBackgroundTintList = ColorStateList.valueOf(p.BORDER)
                indeterminateTintList = ColorStateList.valueOf(p.ACCENT)
            }
            right.row(meter, 10, dp(12))
            speed = label("", 16f, p.ACCENT, true)
            eta = label("", 16f, p.TEXT, true)
            rates = LinearLayout(host).apply {
                addView(stat("实时下载速度", Gravity.START, speed), LayoutParams(0, WRAP_CONTENT, 1f))
                addView(stat("预计剩余时间", Gravity.END, eta), LayoutParams(0, WRAP_CONTENT, 1f))
            }
            right.row(rates, 12)
            if (phase == Phase.INSTALL) right.row(label("写入期间请勿退出启动器。", 13f, p.MUTED), 18)
            else right.row(cancel(), 20)
        }
        amountRow.visibility = if (percent < 0) GONE else VISIBLE
        sizeInfo.visibility = if (stats == null) GONE else VISIBLE
        rates.visibility = sizeInfo.visibility
        if (stats != null) {
            sizes.text = SteamDownloadStats.size(stats.done) + " / " + SteamDownloadStats.size(stats.total)
            speed.text = SteamDownloadStats.size(stats.bytesPerSecond) + "/s"
            eta.text = SteamDownloadStats.remaining(stats.secondsLeft)
        }
        if (percent >= 0) amount.text = "$percent%"
        meter.isIndeterminate = percent < 0
        if (percent >= 0) meter.progress = percent
        detail.text = message
    }

    fun result(summary: String) {
        reset()
        lock(false, true)
        right.row(label("已完成  ·  100%", 21f, p.ACCENT, true))
        right.row(label(summary, 16f), 14)
        right.row(button("完成并返回", true) { actions.leave() }, 22)
    }
}
