package org.pal4.port

import kotlinx.coroutines.*
import org.junit.Assert.*
import org.junit.Test
import org.pal4.port.SteamDiagnostics.Issue
import java.net.UnknownHostException
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import java.io.ByteArrayOutputStream

/** No Steam account, CDN, or real download tokens. All routes run in memory. */
class SteamCdnTest {
    private val log = SteamDiagnostics()
    private val hosts = listOf("slow.invalid", "fast.invalid")
    private val stats = SteamDownloadStats(10)

    @Test fun fastestProbeFirstThenRefreshAccessAndSwitchOnInvalidArchive() = runBlocking {
        var codes = 0
        val gets = mutableListOf<String>()
        val probes = mutableSetOf<String>()
        val route = SteamCdn(hosts, log, { url, _, _, head ->
            if (head) {
                probes.add(url.host)
                if (url.host == hosts.first()) delay(60)
                byteArrayOf()
            } else {
                gets.add(url.host + url.encodedPath)
                if (url.host == hosts.last()) byteArrayOf(0) else byteArrayOf(1)
            }
        }, { (++codes).toULong() }, { error("unexpected auth") }, {})
        val result = route.manifest(23uL) {
            if (it[0] == 0.toByte()) throw SteamCdnFailure(Issue.ZIP)
            it
        }
        assertEquals(hosts.toSet(), probes)
        assertEquals(listOf("fast.invalid/depot/681821/manifest/23/5/1",
            "slow.invalid/depot/681821/manifest/23/5/2"), gets)
        assertArrayEquals(byteArrayOf(1), result)
        assertTrue(log.report()!!.contains(Issue.ZIP.label))
        assertTrue(log.report()!!.contains(SteamDiagnostics.Stage.RENEW.label))
    }

    @Test fun unsupportedHeadStillGetsRealRequestAndSingleHostCanRecover() = runBlocking {
        var codes = 0
        var calls = 0
        val route = SteamCdn(hosts.take(1), log, { _, _, _, head ->
            if (head) throw SteamCdnFailure.http(405)
            if (++calls == 1) throw SteamCdnFailure.http(503)
            byteArrayOf(1)
        }, { (++codes).toULong() }, { error("unexpected auth") }, {})
        route.manifest(9uL) { it }
        assertEquals(2, calls)
        assertEquals(2, codes)
        assertTrue(log.report()!!.contains("HTTP 405"))
        assertTrue(log.report()!!.contains("HTTP 503"))
    }

    @Test fun concurrentChunkRejectionsShareOneRenewalAndDoNotExposeTokens() = runBlocking {
        var auth = 0
        val route = SteamCdn(hosts.take(1), log, { url, _, _, head ->
            when {
                head -> byteArrayOf()
                url.encodedQuery == null -> throw SteamCdnFailure.http(403)
                url.encodedPath.contains("chunk") && url.encodedQuery == "secret=1" -> throw SteamCdnFailure.http(401)
                else -> byteArrayOf(1)
            }
        }, { 17843210uL }, { delay(30); "?secret=${++auth}" }, {})
        route.manifest(9uL) { it }
        List(3) { async { route.chunk("object", 1, stats) { it } } }.awaitAll()
        assertEquals(2, auth)
        val report = log.report()!!
        assertTrue(report.contains("HTTP 403"))
        assertTrue(report.contains("HTTP 401"))
        for (secret in listOf("secret", "17843210", ".invalid", "object", "https://"))
            assertFalse(report.contains(secret))
    }

    @Test fun chunkValidationSwitchesHostAndPenalizesItForNextChunk() = runBlocking {
        val chunkHosts = mutableListOf<String>()
        val route = SteamCdn(hosts, log, { url, _, _, _ ->
            if (url.encodedPath.contains("/chunk/")) chunkHosts.add(url.host)
            byteArrayOf(1)
        }, { 1uL }, { error("unexpected auth") }, {})
        route.manifest(9uL) { it }
        route.chunk("a", 1, stats) {
            if (chunkHosts.size == 1) throw SteamCdnFailure(Issue.CHUNK_INVALID)
            it
        }
        route.chunk("b", 1, stats) { it }
        assertNotEquals(chunkHosts[0], chunkHosts[1])
        assertEquals(chunkHosts[1], chunkHosts[2])
        assertTrue(log.report()!!.contains(Issue.CHUNK_INVALID.label))
    }

    @Test fun allFailuresAreBoundedSanitizedAndDistinctFromStorageErrors() {
        var gets = 0
        var grants = 0
        val route = SteamCdn(hosts, log, { url, _, _, head ->
            if (!head) gets++
            throw UnknownHostException("https://${url.host}/token?secret=bad")
        }, { grants++; 123456789uL }, { error("not used") }, {})
        val error = assertThrows(SteamCdnFailure::class.java) {
            runBlocking { route.manifest(9uL) { it } }
        }
        assertEquals(2, grants)
        assertEquals(3, gets)
        assertEquals(Issue.DNS, error.issue)
        assertNull(error.cause)
        val display = error.message.orEmpty() + log.report()
        assertTrue(display.contains("DNS"))
        assertFalse(display.contains("secret"))
        assertFalse(display.contains(".invalid"))
        assertFalse(display.contains("123456789"))
    }

    @Test fun cancellationDuringProbeNeverTriggersLoginOrAnotherRequest() = runBlocking {
        val entered = CompletableDeferred<Unit>()
        var codes = 0
        val route = SteamCdn(hosts.take(1), log, { _, _, _, head ->
            assertTrue(head)
            entered.complete(Unit)
            awaitCancellation()
        }, { codes++; 1uL }, { error("not used") }, {})
        val job = launch { route.manifest(9uL) { it } }
        withTimeout(3_000) { entered.await() }
        job.cancelAndJoin()
        assertEquals(1, codes)
        assertTrue(job.isCancelled)
    }

    @Test fun timeoutIsClassifiedAndCanBeRetriedWithoutLeakingTheRequest() = runBlocking {
        val error = try {
            log.measure(SteamDiagnostics.Stage.ACCESS, round = 1, timeoutMs = 30) {
                delay(5000)
                "must not be returned"
            }
            null
        } catch (e: SteamCdnFailure) { e }
        assertEquals(Issue.TIMEOUT, error?.issue)
        assertTrue(log.report()!!.contains(Issue.TIMEOUT.label))
    }

    @Test fun noRequestWithoutAccessAndTransientAuthorizationFailureIsRetried() = runBlocking {
        var codes = 0
        val route = SteamCdn(hosts.take(1), log, { _, _, _, _ ->
            assertEquals(2, codes)
            byteArrayOf(1)
        }, { if (++codes == 1) 0uL else 10uL }, { error("not used") }, {})
        route.manifest(9uL) { it }
        assertEquals(2, codes)
        assertTrue(log.report()!!.contains(Issue.AUTH.label))
    }

    @Test fun invalidZipAndInvalidManifestAreDifferentFailures() {
        fun issue(data: ByteArray) = assertThrows(SteamCdnFailure::class.java) {
            SteamDepotDownload.readManifest(data, 9uL, ByteArray(32))
        }.issue
        assertEquals(Issue.ZIP, issue("<html>not a zip</html>".toByteArray()))
        val archive = ByteArrayOutputStream()
        ZipOutputStream(archive).use {
            it.putNextEntry(ZipEntry("manifest"))
            it.write(ByteArray(32))
            it.closeEntry()
        }
        assertEquals(Issue.PARSE, issue(archive.toByteArray()))
    }
}
