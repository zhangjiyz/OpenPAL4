package org.pal4.port

import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withTimeoutOrNull
import org.pal4.port.SteamDiagnostics.Issue
import org.pal4.port.SteamDiagnostics.Stage
import java.io.IOException

/** The only CDN error type allowed to reach the activity. Do not retain an upstream cause:
 * OkHttp and Steam exceptions can contain signed request URLs or server responses. */
internal class SteamCdnFailure(
    val issue: Issue, val status: Int = 0, context: String = "Steam 下载失败"
) : IOException(buildString {
    append(context).append("：").append(issue.label)
    if (status in 100..599) append("（HTTP ").append(status).append('）')
    append('。')
}) {
    fun at(context: String) = SteamCdnFailure(issue, status, context)

    companion object {
        fun http(code: Int) = SteamCdnFailure(when (code) {
            401 -> Issue.AUTH
            403 -> Issue.FORBIDDEN
            in 300..399 -> Issue.REDIRECT
            else -> Issue.HTTP
        }, code)

        fun from(error: Exception) = error as? SteamCdnFailure
            ?: SteamCdnFailure(SteamDiagnostics.classify(error))
    }
}

internal fun elapsedMillis(start: Long): Long = (System.nanoTime() - start) / 1_000_000

internal suspend fun <T : Any> SteamDiagnostics.retry(
    stage: Stage, attempts: Int = 4, timeoutMs: Long = 45_000,
    block: suspend kotlinx.coroutines.CoroutineScope.() -> T
): T {
    var round = 1
    while (true) {
        try {
            return measure(stage, round = round, timeoutMs = timeoutMs, block = block)
        } catch (e: SteamCdnFailure) {
            if (round >= attempts) throw e.at("Steam ${stage.label}失败（已尝试 $round 次）")
            delay(500L shl (round - 1))
            round++
        }
    }
}

/** Bound an individual attempt, not the user's entire transfer. Never retry user cancellation. */
internal suspend fun <T : Any> SteamDiagnostics.measure(
    stage: Stage, node: Int = 0, round: Int, timeoutMs: Long = 20_000,
    block: suspend kotlinx.coroutines.CoroutineScope.() -> T
): T {
    currentCoroutineContext().ensureActive()
    val start = System.nanoTime()
    try {
        val value = withTimeoutOrNull(timeoutMs, block) ?: throw SteamCdnFailure(Issue.TIMEOUT)
        if (stage != Stage.CHUNK || round > 1) record(stage, node, round, elapsedMillis(start))
        return value
    } catch (error: Exception) {
        currentCoroutineContext().ensureActive()
        val failure = SteamCdnFailure.from(error)
        record(stage, node, round, elapsedMillis(start), failure.issue, failure.status)
        throw failure
    }
}
