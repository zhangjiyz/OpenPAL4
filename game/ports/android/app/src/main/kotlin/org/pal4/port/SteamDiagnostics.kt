package org.pal4.port

import java.io.EOFException
import java.io.IOException
import java.net.ConnectException
import java.net.NoRouteToHostException
import java.net.SocketException
import java.net.UnknownHostException
import java.security.GeneralSecurityException
import java.util.ArrayDeque
import java.util.Collections
import java.util.IdentityHashMap
import java.util.zip.ZipException
import javax.net.ssl.SSLException

/** Bounded, in-memory diagnostics. Inputs contain no free-form network or account data. */
internal class SteamDiagnostics {
    enum class Stage(val label: String) {
        LICENSE("验证游戏授权"), VERSION("读取游戏版本"), SERVERS("获取节点列表"),
        ACCESS("获取清单访问许可"), RENEW("刷新清单访问许可"), PROBE("测试节点"), MANIFEST("获取清单"),
        CDN_AUTH("获取节点授权"), CHUNK("下载数据块")
    }

    enum class Issue(val label: String) {
        DNS("DNS 域名解析失败"), TIMEOUT("请求超时"), TLS("TLS 安全连接失败"), CONNECT("无法连接"),
        HTTP("HTTP 请求失败"), REDIRECT("服务器重定向"), FORBIDDEN("访问被拒绝"), AUTH("授权失败"),
        TOO_LARGE("响应超过大小限制"), ZIP("压缩数据无效"), PARSE("数据格式无效"),
        MISMATCH("校验不匹配"), DECRYPT("解密失败"), CHUNK_INVALID("数据块无效"),
        NETWORK("网络错误"), OTHER("其他错误")
    }

    private data class Event(
        val sequence: Long, val atMs: Long, val stage: Stage, val node: Int, val round: Int,
        val elapsedMs: Long, val issue: Issue?, val status: Int
    )

    private val started = System.nanoTime()
    private val events = ArrayDeque<Event>()
    private var lastFailure: Event? = null
    private var sequence = 0L

    @Synchronized fun record(
        stage: Stage, node: Int = 0, round: Int = 0, elapsedMs: Long = 0,
        issue: Issue? = null, status: Int = 0
    ) {
        // HTTP statuses are numeric only: URL, headers, exception messages and
        // other server-provided strings cannot enter this diagnostic record.
        val code = status.takeIf { it in 100..599 } ?: 0
        val resolved = when {
            code == 401 -> Issue.AUTH
            code == 403 -> Issue.FORBIDDEN
            code in 300..399 -> Issue.REDIRECT
            code >= 400 -> issue ?: Issue.HTTP
            else -> issue
        }
        val event = Event(++sequence, ((System.nanoTime() - started).coerceAtLeast(0) / 1_000_000)
            .coerceAtMost(MAX_TIME_MS), stage, node.coerceIn(0, 9999), round.coerceIn(0, 9999),
            elapsedMs.coerceIn(0, MAX_TIME_MS), resolved, code)
        if (events.size == MAX_EVENTS) events.removeFirst()
        events.addLast(event)
        if (resolved != null) lastFailure = event
    }

    @Synchronized fun report(): String? {
        if (events.isEmpty()) return null
        val version = BuildConfig.VERSION_NAME.takeIf { VERSION.matches(it) } ?: "未知"
        return buildString {
            append("OpenPAL4 Android ").append(version).append(" · Steam 游戏数据下载诊断\n")
            val failure = lastFailure
            if (failure != null && events.none { it.sequence == failure.sequence }) {
                append("最近一次失败（已滚出记录）：").append(format(failure)).append('\n')
            }
            events.forEach { append(format(it)).append('\n') }
        }.trimEnd()
    }

    private fun format(event: Event): String = buildString {
        append("+").append(event.atMs).append("ms ").append(event.stage.label)
        if (event.node > 0) append(" · 节点 ").append(event.node)
        if (event.round > 0) append(" · 第 ").append(event.round).append(" 轮")
        append(" · 耗时 ").append(event.elapsedMs).append("ms")
        if (event.status > 0) append(" · HTTP ").append(event.status)
        append(" · ").append(event.issue?.label ?: "成功")
    }

    companion object {
        private const val MAX_EVENTS = 24
        private const val MAX_TIME_MS = 86_400_000L
        private val VERSION = Regex("[0-9]{1,5}(?:\\.[0-9]{1,5}){1,4}(?:-[A-Za-z0-9.-]{1,20})?")

        /** Classify by type only, including causes, without accessing any exception text. */
        fun classify(error: Throwable): Issue {
            val seen = Collections.newSetFromMap(IdentityHashMap<Throwable, Boolean>())
            var current: Throwable? = error
            var result = Issue.OTHER
            while (current != null && seen.add(current) && seen.size <= 16) {
                val candidate = when (current) {
                    is UnknownHostException -> Issue.DNS
                    is java.io.InterruptedIOException,
                    is java.util.concurrent.TimeoutException, is kotlinx.coroutines.TimeoutCancellationException -> Issue.TIMEOUT
                    is SSLException -> Issue.TLS
                    is ConnectException, is NoRouteToHostException -> Issue.CONNECT
                    is ZipException -> Issue.ZIP
                    is GeneralSecurityException -> Issue.DECRYPT
                    is SecurityException -> Issue.AUTH
                    is EOFException, is IllegalArgumentException -> Issue.PARSE
                    is SocketException, is IOException -> Issue.NETWORK
                    else -> Issue.OTHER
                }
                // A concrete inner cause is more useful than an outer wrapper.
                if (candidate != Issue.OTHER && (result == Issue.OTHER || result == Issue.NETWORK))
                    result = candidate
                current = current.cause
            }
            return result
        }
    }
}
