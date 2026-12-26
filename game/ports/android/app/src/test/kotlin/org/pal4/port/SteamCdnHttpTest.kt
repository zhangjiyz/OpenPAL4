package org.pal4.port

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Response
import okhttp3.ResponseBody
import okhttp3.ResponseBody.Companion.toResponseBody
import okhttp3.MediaType
import okhttp3.HttpUrl.Companion.toHttpUrl
import okio.Buffer
import org.junit.Assert.*
import org.junit.Test
import java.io.IOException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

class SteamCdnHttpTest {
    private val url = "https://cdn.invalid/object".toHttpUrl()

    private fun client(handler: (okhttp3.Request) -> Response) =
        OkHttpClient.Builder().addInterceptor { chain -> handler(chain.request()) }.build()

    private fun response(request: okhttp3.Request, code: Int, body: ResponseBody? = null) =
        Response.Builder().request(request).protocol(Protocol.HTTP_1_1).code(code)
            .message("test").body(body ?: ByteArray(0).toResponseBody()).build()

    @Test fun getReturnsOnlyHttp200BodyAndHeadAcceptsAnySuccessWithoutBody() = runBlocking {
        var observedMethod = ""
        val http = SteamCdnHttp(client { request ->
            observedMethod = request.method
            if (request.method == "HEAD") response(request, 204)
            else response(request, 200, "manifest".toResponseBody())
        })
        assertArrayEquals("manifest".toByteArray(), http.request(url, 128))
        assertEquals("GET", observedMethod)
        assertArrayEquals(ByteArray(0), http.request(url, 0, head = true))
        assertEquals("HEAD", observedMethod)
    }

    @Test fun redirectsAreNotFollowedAndNon200GetUsesHttpFailure() = runBlocking {
        var requests = 0
        val http = SteamCdnHttp(client { request ->
            requests++
            response(request, if (request.url.encodedPath == "/object") 302 else 200,
                ByteArray(0).toResponseBody())
                .newBuilder().header("Location", "https://cdn.invalid/elsewhere").build()
        })
        try {
            http.request(url, 64)
            fail("redirect response was accepted or followed")
        } catch (error: SteamCdnFailure) {
            assertEquals(SteamDiagnostics.Issue.REDIRECT, error.issue)
            assertEquals(302, error.status)
        }
        assertEquals(1, requests)
    }

    @Test fun headNonSuccessAndGetOversizeThrowTypedFailures() = runBlocking {
        val status = SteamCdnHttp(client { response(it, 403) })
        try {
            status.request(url, 0, head = true)
            fail("failed HEAD was accepted")
        } catch (_: SteamCdnFailure) { }

        val largeKnown = SteamCdnHttp(client {
            response(it, 200, ByteArray(12).toResponseBody())
        })
        try {
            largeKnown.request(url, 8)
            fail("known oversized response was accepted")
        } catch (_: SteamCdnFailure) { }

        val largeUnknown = SteamCdnHttp(client {
            val bytes = "123456789".toByteArray()
            val source = Buffer().write(bytes)
            val body = object : ResponseBody() {
                override fun contentType(): MediaType? = null
                override fun contentLength(): Long = -1
                override fun source() = source
            }
            response(it, 200, body)
        })
        try {
            largeUnknown.request(url, 8)
            fail("unknown-length oversized response was accepted")
        } catch (_: SteamCdnFailure) { }
    }

    @Test fun cancellationCancelsTheQueuedOkHttpCall() = runBlocking {
        val entered = CountDownLatch(1)
        val release = CountDownLatch(1)
        val http = SteamCdnHttp(client { request ->
            entered.countDown()
            release.await(5, TimeUnit.SECONDS)
            response(request, 200, "late".toResponseBody())
        })
        val pending = async(Dispatchers.IO) { http.request(url, 32) }
        try {
            assertTrue(withContext(Dispatchers.IO) { entered.await(3, TimeUnit.SECONDS) })
            pending.cancelAndJoin()
            assertTrue(pending.isCancelled)
        } finally {
            release.countDown()
        }
    }

    @Test fun boundedStreamAcceptsExactLimitAndRejectsOneExtraByte() {
        assertArrayEquals("1234".toByteArray(), "1234".byteInputStream().readSteamBounded(4))
        try {
            "12345".byteInputStream().readSteamBounded(4)
            fail("overflow was accepted")
        } catch (_: SteamCdnFailure) { }
        try {
            ByteArray(0).inputStream().readSteamBounded(-1)
            fail("negative limit was accepted")
        } catch (_: IllegalArgumentException) { }
    }
}
