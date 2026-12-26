package org.pal4.port

import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import okhttp3.HttpUrl
import org.pal4.port.SteamDiagnostics.Issue
import org.pal4.port.SteamDiagnostics.Stage

/** One authorized depot session. Tokens, measurements and penalties never cross accounts. */
internal class SteamCdn(
    hosts: List<String>,
    private val diagnostics: SteamDiagnostics,
    private val request: suspend (HttpUrl, Int, SteamDownloadStats?, Boolean) -> ByteArray,
    private val access: suspend () -> ULong,
    private val authorize: suspend (String) -> String,
    private val status: (String) -> Unit
) {
    private class Node(val id: Int, val host: String) {
        val authLock = Mutex()
        @Volatile var token: String? = null
        var latency = 0L
        var sample = 0L
        var busy = 0
        var failedAt: Long? = null

        fun url(path: String, auth: String?) = HttpUrl.Builder().scheme("https").host(host)
            .addPathSegments("depot/${SteamDepotDownload.DEPOT}/$path").encodedQuery(auth).build()
    }

    private val nodes = hosts.distinct().take(6).mapIndexed { i, host -> Node(i + 1, host) }
    init { require(nodes.isNotEmpty()) }

    // Probe with HEAD only: no second copy of the manifest, no arbitrary speed-test server.
    // Some caches reject HEAD but serve GET. Keep such candidates as fallbacks.
    private suspend fun probe(path: String) = coroutineScope {
        status("正在测试 ${nodes.size} 个 Steam 下载节点…")
        nodes.map { node ->
            async {
                val start = System.nanoTime()
                try {
                    diagnostics.measure(Stage.PROBE, node.id, 1, 4_000) {
                        request(node.url(path, null), 0, null, true)
                    }
                    node.latency = elapsedMillis(start).coerceAtLeast(1)
                } catch (failure: SteamCdnFailure) {
                    node.latency = if (failure.status in listOf(401, 403, 405, 501)) 5_000 else 10_000
                }
            }
        }.awaitAll()
    }

    // Prefer healthy, idle routes. For large chunks smooth real transfer times,
    // normalized to 256 KiB, instead of assuming that low latency means high throughput.
    @Synchronized private fun acquire(tried: Set<Int>): Node {
        val now = System.nanoTime()
        return nodes.asSequence().filterNot { it.id in tried }.minWith(
            compareBy<Node> { it.failedAt?.let { t -> now - t < 30_000_000_000L } == true }
                .thenBy { (if (it.sample > 0) it.sample else it.latency) * (1 + it.busy) }
                .thenBy { it.id }
        ).also { it.busy++ }
    }

    @Synchronized private fun release(node: Node, elapsed: Long, size: Int) {
        node.busy--
        if (size <= 0) {
            node.failedAt = System.nanoTime()
            return
        }
        node.failedAt = null
        if (node.latency >= 5_000) node.latency = elapsed.coerceAtLeast(1)
        if (size >= 64 * 1024) {
            val sample = (elapsed * 262144 / size).coerceAtLeast(1)
            node.sample = if (node.sample == 0L) sample else (3 * node.sample + sample) / 4
        }
    }

    private suspend fun accessCode(stage: Stage) =
        diagnostics.retry(stage, attempts = 3, timeoutMs = 12_000) {
            access().also { if (it == 0uL) throw SteamCdnFailure(Issue.AUTH) }
        }

    suspend fun <T : Any> manifest(gid: ULong, decode: (ByteArray) -> T): T {
        var code = accessCode(Stage.ACCESS)
        fun path() = "manifest/$gid/5/$code"
        probe(path())
        val tried = mutableSetOf<Int>()
        // Retry the first candidate once at the end with fresh authorization, even
        // if Steam only supplied one host. Never request codes in an unbounded loop.
        val attempts = nodes.size + 1
        for (round in 1..attempts) {
            if (round == 2) {
                status("清单请求失败，正在重新获取 Steam 访问许可…")
                code = accessCode(Stage.RENEW)
                nodes.forEach { it.token = null }
            }
            if (tried.size == nodes.size) tried.clear()
            val node = acquire(tried)
            tried.add(node.id)
            status("正在下载并校验 Steam 清单 · 节点 ${node.id} · 第 $round 次")
            try {
                return download(node, Stage.MANIFEST, round, path(), MAX_MANIFEST, null, decode)
            } catch (e: SteamCdnFailure) {
                if (round == attempts) throw e.at("Steam 清单获取失败（节点 ${node.id}，已尝试 $round 次）")
            }
        }
        error("unreachable")
    }

    suspend fun chunk(
        id: String, size: Int, stats: SteamDownloadStats, decode: (ByteArray) -> ByteArray
    ): ByteArray {
        val tried = mutableSetOf<Int>()
        val attempts = maxOf(4, nodes.size)
        for (round in 1..attempts) {
            if (tried.size == nodes.size) {
                tried.clear()
                delay(500L * (round - 1))
            }
            val node = acquire(tried)
            tried.add(node.id)
            try {
                return download(node, Stage.CHUNK, round, "chunk/$id", size, stats, decode)
            } catch (e: SteamCdnFailure) {
                if (round == attempts) throw e.at("Steam 数据块下载失败（节点 ${node.id}，已尝试 $round 次）")
            }
        }
        error("unreachable")
    }

    private suspend fun <T : Any> download(
        node: Node, stage: Stage, round: Int, path: String, limit: Int, stats: SteamDownloadStats?,
        decode: (ByteArray) -> T
    ): T {
        val start = System.nanoTime()
        var verifiedBytes = 0
        try {
            return diagnostics.measure(stage, node.id, round, if (stage == Stage.MANIFEST) 18_000 else 35_000) {
                val data = fetch(node, path, limit, stats, stage, round)
                decode(data).also { verifiedBytes = data.size }
            }
        } finally {
            release(node, elapsedMillis(start), verifiedBytes)
        }
    }

    private suspend fun fetch(
        node: Node, path: String, limit: Int, stats: SteamDownloadStats?, stage: Stage, round: Int
    ): ByteArray {
        val sent = node.token
        try {
            return request(node.url(path, sent), limit, stats, false)
        } catch (e: SteamCdnFailure) {
            if (e.status != 401 && e.status != 403) throw e
            diagnostics.record(stage, node.id, round, issue = e.issue, status = e.status)
        }
        // Parallel chunks that received a rejection for the same token share one refresh.
        val renewed = node.authLock.withLock {
            node.token?.takeIf { it != sent } ?: diagnostics.measure(Stage.CDN_AUTH, node.id, round, 8_000) {
                authorize(node.host).removePrefix("?").also {
                    if (it.isBlank()) throw SteamCdnFailure(Issue.AUTH)
                    node.token = it
                }
            }
        }
        return request(node.url(path, renewed), limit, stats, false)
    }

    companion object { const val MAX_MANIFEST = 8 * 1024 * 1024 }
}
