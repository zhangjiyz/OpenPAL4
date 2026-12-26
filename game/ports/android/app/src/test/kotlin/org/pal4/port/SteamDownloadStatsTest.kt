package org.pal4.port

import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.*
import org.junit.Test
import java.util.concurrent.Executors

class SteamDownloadStatsTest {
    private val second = 1_000_000_000L

    @Test fun resumeAndCompressionUseSeparateByteCounts() {
        val stats = SteamDownloadStats(10_000L, 0)
        stats.advance(4_000, false)
        val cached = stats.snapshot(second)
        assertEquals(40, cached.percent)
        assertEquals(0L, cached.bytesPerSecond)
        assertNull(cached.secondsLeft)
        stats.network(ByteArray(500).inputStream()).use {
            assertNotEquals(-1, it.read())
            assertEquals(499, it.readBytes().size)
        }
        stats.advance(2_000, true)
        val sample = stats.snapshot(2 * second)
        assertEquals(6_000L, sample.done)
        assertEquals(250L, sample.bytesPerSecond)
        assertEquals(4L, sample.secondsLeft)
    }

    @Test fun stalledReadsDecayAndResumeWithoutPhantomTraffic() {
        val stats = SteamDownloadStats(50_000, 0)
        stats.network(ByteArray(1_000).inputStream()).readBytes()
        stats.advance(1_000, true)
        assertNull(stats.snapshot(second / 2).secondsLeft)
        assertEquals(1_000L, stats.snapshot(second).bytesPerSecond)
        val stalled = stats.snapshot(4 * second)
        assertEquals(0L, stalled.bytesPerSecond)
        assertNull(stalled.secondsLeft)
        for (n in 5L..20L) stats.snapshot(n * second)
        stats.network(ByteArray(600).inputStream()).readBytes()
        stats.advance(600, true)
        assertEquals(200L, stats.snapshot(21 * second).bytesPerSecond)
    }

    @Test fun concurrentResponsesAndRetriesNeverDoubleCountLogicalContent() {
        val stats = SteamDownloadStats(6_000_000_000L, 0)
        val pool = Executors.newFixedThreadPool(3)
        try {
            List(3) {
                pool.submit {
                    stats.network(ByteArray(900).inputStream()).readBytes()
                    stats.advance(1_000_000_000, true)
                }
            }.forEach { it.get() }
        } finally { pool.shutdown() }
        stats.network(ByteArray(300).inputStream()).readBytes() // unsuccessful attempt
        val sample = stats.snapshot(3 * second)
        assertEquals(1000L, sample.bytesPerSecond)
        assertEquals(50, sample.percent)
        assertEquals(3L, sample.secondsLeft)
        stats.advance(3_000_000_000, false)
        assertEquals(99, stats.snapshot(4 * second).percent)
        assertEquals(0L, stats.snapshot(4 * second).secondsLeft)
    }

    @Test fun liveRateRefreshesWithoutPercentChangeAndResetsBetweenPhases() = runBlocking {
        val tick = CompletableDeferred<SteamDownloadStats.Snapshot>()
        val cloud = CompletableDeferred<SteamDownloadStats.Snapshot>()
        var last: SteamDownloadStats.Snapshot? = null
        val progress = SteamProgress { label, _, sample ->
            last = sample
            if (sample != null && sample.bytesPerSecond > 0) tick.complete(sample)
            if (sample != null && label == "云存档") cloud.complete(sample)
        }
        progress.downloading("游戏", "校验", 10_000) {
            it.network(ByteArray(300).inputStream()).readBytes()
            val sample = withTimeout(5000) { tick.await() }
            assertEquals(0, sample.percent)
            assertEquals(10_000L, sample.total)
            it.advance(10_000, true)
        }
        assertNull(last)
        progress.downloading("云存档", "校验", 400) { it.advance(400, true) }
        progress.publishing(true, 0, 2)
        assertEquals(400L, cloud.await().total)
        assertEquals(0L, cloud.await().bytesPerSecond)
        assertNull(cloud.await().secondsLeft)
        assertNull(last)
    }

    @Test fun humanReadableSizesAndDurations() {
        assertEquals("3.31 GB", SteamDownloadStats.size(3_307_325_156))
        assertEquals("12.50 MB", SteamDownloadStats.size(12_500_000))
        assertEquals("6.0 KB", SteamDownloadStats.size(6_000))
        assertEquals("0 B", SteamDownloadStats.size(0))
        assertEquals("计算中…", SteamDownloadStats.remaining(null))
        assertEquals("42 秒", SteamDownloadStats.remaining(42))
        assertEquals("3 分 9 秒", SteamDownloadStats.remaining(189))
        assertEquals("2 小时 3 分", SteamDownloadStats.remaining(7380))
    }
}
