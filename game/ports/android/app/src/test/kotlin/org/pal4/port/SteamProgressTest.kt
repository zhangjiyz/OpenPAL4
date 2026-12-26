package org.pal4.port

import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class SteamProgressTest {
    @get:Rule val workspace = TemporaryFolder()
    private val events = mutableListOf<Pair<String, Int>>()
    private val progress = SteamProgress { text, percent, _ -> events.add(text to percent) }

    @Test fun lastByteIsNotTransactionCompletion() {
        val update = progress.meter("写入", "检查包尾") { "  1 / 2" }
        update(99, 100)
        assertEquals("写入  1 / 2" to 99, events.last())
        update(100, 100)
        update(100, 100)
        assertEquals("检查包尾" to -1, events.last())
        assertEquals(3, events.size)
        progress.publishing(false, 0, 2)
        assertEquals("正在安装游戏资源  0 / 2" to 0, events.last())
        progress.publishing(false, 2, 2)
        assertEquals(-1, events.last().second)
        progress.publishing(true, 0, 150)
        assertTrue(events.last().first.contains("存档"))
        progress.publishing(true, 150, 150)
        progress.publishing(true, 0, 0)
        assertTrue(events.all { it.second in -1..99 })
    }

    @Test fun cleanupOnlyRemovesRequestedScratchTree() {
        val cache = workspace.newFolder("cache")
        val pending = workspace.newFile("resume")
        cache.resolve("nested").mkdir()
        cache.resolve("nested/file").writeText("fixture")
        assertTrue(progress.cleanup(cache, "清理"))
        assertFalse(cache.exists())
        assertTrue(pending.isFile)
        assertTrue(progress.cleanup(cache, "重试"))
        assertEquals("清理" to -1, events.first())
        assertTrue(events.all { it.second == -1 })
    }
}
