package org.pal4.port

import org.junit.Assert.*
import org.junit.Test
import java.io.IOException
import java.net.ConnectException
import java.net.SocketTimeoutException
import java.net.UnknownHostException
import java.security.GeneralSecurityException
import java.util.concurrent.CountDownLatch
import java.util.zip.ZipException
import javax.net.ssl.SSLException

class SteamDiagnosticsTest {
    @Test fun emptyAndSuccessfulReportsAreDistinct() {
        val diagnostics = SteamDiagnostics()
        assertNull(diagnostics.report())
        diagnostics.record(SteamDiagnostics.Stage.SERVERS, elapsedMs = 120, status = 200)
        val report = diagnostics.report()!!
        assertTrue(report.contains("Steam 游戏数据下载诊断"))
        assertTrue(report.contains("获取节点列表"))
        assertTrue(report.contains("耗时 120ms"))
        assertTrue(report.contains("HTTP 200"))
        assertTrue(report.contains("成功"))
    }

    @Test fun statusesAreClassifiedWithoutAnyServerText() {
        val diagnostics = SteamDiagnostics()
        diagnostics.record(SteamDiagnostics.Stage.MANIFEST, node = 2, round = 3, status = 302)
        diagnostics.record(SteamDiagnostics.Stage.CDN_AUTH, status = 401)
        diagnostics.record(SteamDiagnostics.Stage.PROBE, status = 403)
        diagnostics.record(SteamDiagnostics.Stage.CHUNK, status = 503)
        val report = diagnostics.report()!!
        assertTrue(report.contains("节点 2"))
        assertTrue(report.contains("第 3 轮"))
        assertTrue(report.contains("HTTP 302 · 服务器重定向"))
        assertTrue(report.contains("HTTP 401 · 授权失败"))
        assertTrue(report.contains("HTTP 403 · 访问被拒绝"))
        assertTrue(report.contains("HTTP 503 · HTTP 请求失败"))
    }

    @Test fun exceptionClassificationNeverReadsMessages() {
        val sensitive = "https://example.invalid/token?secret=user"
        val diagnostics = SteamDiagnostics()
        val cases = listOf(
            UnknownHostException(sensitive) to SteamDiagnostics.Issue.DNS,
            SocketTimeoutException(sensitive) to SteamDiagnostics.Issue.TIMEOUT,
            SSLException(sensitive) to SteamDiagnostics.Issue.TLS,
            ConnectException(sensitive) to SteamDiagnostics.Issue.CONNECT,
            ZipException(sensitive) to SteamDiagnostics.Issue.ZIP,
            GeneralSecurityException(sensitive) to SteamDiagnostics.Issue.DECRYPT,
            IllegalArgumentException(sensitive) to SteamDiagnostics.Issue.PARSE,
            IOException(sensitive) to SteamDiagnostics.Issue.NETWORK,
        )
        cases.forEach { (exception, expected) ->
            assertEquals(expected, SteamDiagnostics.classify(RuntimeException(sensitive, exception)))
            diagnostics.record(SteamDiagnostics.Stage.MANIFEST, issue = SteamDiagnostics.classify(exception))
        }
        val report = diagnostics.report()!!
        assertFalse(report.contains(sensitive))
        assertFalse(report.contains("example.invalid"))
        assertFalse(report.contains("token"))
    }

    @Test fun recordsAreBoundedAndMostRecentFailureSurvivesSuccesses() {
        val diagnostics = SteamDiagnostics()
        diagnostics.record(SteamDiagnostics.Stage.MANIFEST, node = 1, issue = SteamDiagnostics.Issue.MISMATCH)
        repeat(1000) { diagnostics.record(SteamDiagnostics.Stage.PROBE, node = it, elapsedMs = Long.MAX_VALUE) }
        val report = diagnostics.report()!!
        assertTrue(report.length < 4096)
        assertTrue(report.contains("最近一次失败（已滚出记录）"))
        assertTrue(report.contains("校验不匹配"))
        assertFalse(report.contains("节点 1 · 耗时 86400000ms · 成功"))
        assertTrue(report.contains("耗时 86400000ms"))
    }

    @Test fun concurrentEventsRemainIntactAndBounded() {
        val diagnostics = SteamDiagnostics()
        val start = CountDownLatch(1)
        val threads = List(8) { worker ->
            Thread {
                start.await()
                repeat(200) { diagnostics.record(SteamDiagnostics.Stage.PROBE, node = worker + 1, round = it + 1) }
            }.apply { start() }
        }
        start.countDown()
        threads.forEach { it.join() }
        val report = diagnostics.report()!!
        assertEquals(25, report.lines().size)
        assertTrue(report.length < 4096)
        assertTrue(report.lines().drop(1).all { it.contains("测试节点") && it.endsWith("成功") })
    }
}
