package org.pal4.port

import java.io.FilterInputStream
import java.io.InputStream
import java.util.Locale
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.ceil
import kotlin.math.roundToLong

/** One download phase. HTTP payload bytes can differ from the logical file sizes
 * due to compression, retries and resume. Never divide one unit by the other. */
internal class SteamDownloadStats(private val total: Long, startNanos: Long = System.nanoTime()) {
    data class Snapshot(val done: Long, val total: Long, val bytesPerSecond: Long, val secondsLeft: Long?) {
        val percent get() = if (total > 0) (done * 100 / total).coerceIn(0, 99).toInt() else -1
    }

    private data class Sample(val time: Long, val network: Long, val useful: Long)
    private val samples = ArrayDeque<Sample>().apply { add(Sample(startNanos, 0, 0)) }
    private val received = AtomicLong()
    private var useful = 0L
    private var done = 0L

    // Wrap just the HTTP body, before decompression. Parallel depot readers share this counter.
    fun network(source: InputStream): InputStream = object : FilterInputStream(source) {
        override fun read(): Int = source.read().also { if (it >= 0) received.incrementAndGet() }
        override fun read(buffer: ByteArray, offset: Int, length: Int): Int =
            source.read(buffer, offset, length).also { if (it > 0) received.addAndGet(it.toLong()) }
    }

    @Synchronized fun advance(bytes: Long, fromNetwork: Boolean) {
        done += bytes
        if (fromNetwork) useful += bytes
    }

    // A short speed window reacts to stalls. A longer ETA window smooths out
    // chunk verification and the many small, sequential Steam Cloud requests.
    @Synchronized fun snapshot(now: Long = System.nanoTime()): Snapshot {
        val wire = received.get()
        if (now > samples.last().time) samples.add(Sample(now, wire, useful))
        while (samples.size > 1 && now - samples[1].time >= 12 * SECOND) samples.removeFirst()
        val recent = samples.lastOrNull { now - it.time >= 3 * SECOND } ?: samples.first()
        val rate = if (now <= recent.time) 0L else
            ((wire - recent.network).toDouble() * SECOND / (now - recent.time)).roundToLong()
        val base = samples.first()
        val elapsed = now - base.time
        val delta = useful - base.useful
        val eta = when {
            total <= 0 -> null
            done >= total -> 0L
            elapsed < SECOND || rate == 0L || delta <= 0 -> null
            else -> ceil((total - done).toDouble() / delta * elapsed / SECOND).toLong()
        }
        return Snapshot(done, total, rate, eta)
    }

    companion object {
        private const val SECOND = 1_000_000_000L

        fun size(bytes: Long): String = when {
            bytes >= 1_000_000_000 -> String.format(Locale.ROOT, "%.2f GB", bytes / 1e9)
            bytes >= 1_000_000 -> String.format(Locale.ROOT, "%.2f MB", bytes / 1e6)
            bytes >= 1_000 -> String.format(Locale.ROOT, "%.1f KB", bytes / 1e3)
            else -> "$bytes B"
        }

        fun remaining(seconds: Long?): String = when {
            seconds == null -> "计算中…"
            seconds >= 3600 -> "${seconds / 3600} 小时 ${seconds / 60 % 60} 分"
            seconds >= 60 -> "${seconds / 60} 分 ${seconds % 60} 秒"
            else -> "$seconds 秒"
        }
    }
}
