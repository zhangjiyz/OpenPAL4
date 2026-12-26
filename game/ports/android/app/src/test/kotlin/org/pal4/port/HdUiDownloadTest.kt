package org.pal4.port

import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

class HdUiDownloadTest {
    @get:Rule val temporary = TemporaryFolder()
    private val tag = "hd-ui-v1.0.0"
    private val name = "OpenPAL4-HD-UI-1.0.0.zip"
    private val payload = ByteArray(400_000) { (it * 31).toByte() }
    private val digest = SteamPackage.hex(MessageDigest.getInstance("SHA-256").digest(payload))
    private val progress = SteamProgress { _, _, _ -> }
    private val urls = mutableListOf<String>()
    private val requests = mutableListOf<Fake>()

    private class Fake(url: URL, private val status: Int, private val bytes: ByteArray,
                       private val headers: Map<String, String> = emptyMap(),
                       private val interrupted: Boolean = false) : HttpURLConnection(url) {
        override fun disconnect() {}
        override fun usingProxy() = false
        override fun connect() {}
        override fun getResponseCode() = status
        override fun getHeaderField(name: String): String? = headers.entries.firstOrNull {
            it.key.equals(name, ignoreCase = true)
        }?.value
        override fun getContentLengthLong() = headers["Content-Length"]?.toLong() ?: -1L
        override fun getInputStream(): java.io.InputStream {
            if (!interrupted) return ByteArrayInputStream(bytes)
            return object : ByteArrayInputStream(bytes) {
                override fun read(data: ByteArray, offset: Int, length: Int): Int {
                    if (pos >= count) throw IOException("connection lost")
                    return super.read(data, offset, length)
                }
            }
        }
    }

    private fun open(factory: (URL) -> Fake): (URL) -> HttpURLConnection = { url ->
        urls.add(url.toString())
        factory(url).also { requests.add(it) }
    }

    @Test fun verifiedExistingCacheNeverRequestsNetwork() = runBlocking {
        temporary.newFile(name).writeBytes(payload)
        val result = HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress) {
            throw AssertionError("unexpected download")
        }
        assertArrayEquals(payload, result.readBytes())
    }

    @Test fun liveReleaseMatchesPublisherArchiveAndReusesCache() = runBlocking {
        val fixture = System.getenv("PAL4_TEST_HD_RELEASE")
        org.junit.Assume.assumeNotNull(fixture)
        val archive = java.io.File(fixture)
        val hash = SteamPackage.hex(MessageDigest.getInstance("SHA-256").digest(archive.readBytes()))
        val release = "hd-ui-v" + archive.name.removePrefix("OpenPAL4-HD-UI-").removeSuffix(".zip")
        val downloaded = HdUiDownload.fetch(temporary.root, release, archive.name, archive.length(), hash, progress)
        assertEquals(archive.length(), downloaded.length())
        val cached = HdUiDownload.fetchFrom(temporary.root, release, archive.name, archive.length(), hash, progress) {
            throw AssertionError("verified public ZIP requested twice")
        }
        assertEquals(downloaded, cached)
    }

    @Test fun validPartialUsesRangeAndAppendsOnlyTheMissingBytes() = runBlocking {
        val offset = 100_000
        temporary.newFile("$name.part").writeBytes(payload.copyOf(offset))
        val result = HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress,
            open { Fake(it, 206, payload.copyOfRange(offset, payload.size), mapOf(
                "Content-Range" to "bytes $offset-${payload.size - 1}/${payload.size}")) })
        assertEquals("bytes=$offset-", requests.single().getRequestProperty("Range"))
        assertArrayEquals(payload, result.readBytes())
        assertFalse(java.io.File(temporary.root, "$name.part").exists())
    }

    @Test fun serverIgnoringRangeRestartsWithoutDuplicatingPrefix() = runBlocking {
        temporary.newFile("$name.part").writeBytes(payload.copyOf(1000))
        val result = HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress,
            open { Fake(it, 200, payload) })
        assertArrayEquals(payload, result.readBytes())
    }

    @Test fun rejectedRangeRestartsFromZero() = runBlocking {
        temporary.newFile("$name.part").writeBytes(payload.copyOf(1000))
        val result = HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress,
            open { if (requests.isEmpty()) Fake(it, 416, byteArrayOf()) else Fake(it, 200, payload) })
        assertNull(requests.last().getRequestProperty("Range"))
        assertArrayEquals(payload, result.readBytes())
    }

    @Test fun interruptedTransferResumesOnRetry() = runBlocking {
        val offset = 100_000
        var attempt = 0
        val result = HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress,
            open {
                attempt++
                if (attempt == 1) Fake(it, 200, payload.copyOf(offset), interrupted = true)
                else Fake(it, 206, payload.copyOfRange(offset, payload.size), mapOf(
                    "Content-Range" to "bytes $offset-${payload.size - 1}/${payload.size}"))
            })
        assertEquals("bytes=$offset-", requests[1].getRequestProperty("Range"))
        assertArrayEquals(payload, result.readBytes())
    }

    @Test fun corruptResponseFallsBackAndIsHashChecked() = runBlocking {
        val result = HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress,
            open { url ->
                if (url.host == "gitee.com") Fake(url, 200, ByteArray(payload.size))
                else Fake(url, 200, payload)
            })
        assertEquals(listOf("gitee.com", "gitee.com", "github.com"), urls.map { URL(it).host })
        assertArrayEquals(payload, result.readBytes())
    }

    @Test fun rejectInvalidRangeAndUntrustedRedirect() = runBlocking {
        temporary.newFile("$name.part").writeBytes(payload.copyOf(1000))
        try {
            HdUiDownload.fetchFrom(temporary.root, tag, name, payload.size.toLong(), digest, progress,
                open { Fake(it, 206, payload, mapOf("Content-Range" to "bytes 0-3/4")) })
            fail("invalid range accepted")
        } catch (_: IOException) { }
        assertEquals(1000L, java.io.File(temporary.root, "$name.part").length())
        assertFalse(HdUiDownload.trusted(URL("https://gitee.com.evil.example/$name"), tag, name))
        assertFalse(HdUiDownload.trusted(URL("http://foruda.gitee.com/attach_file/1/$name"), tag, name))
        assertFalse(HdUiDownload.trusted(URL("https://foruda.gitee.com/attach_file/1/$name.zip"), tag, name))
        assertTrue(HdUiDownload.trusted(URL("https://foruda.gitee.com/attach_file/1/$name?token=x"), tag, name))
    }
}
