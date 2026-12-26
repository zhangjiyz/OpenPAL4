package org.pal4.port

import okhttp3.HttpUrl
import okhttp3.OkHttpClient
import okhttp3.Request
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.util.concurrent.TimeUnit
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlinx.coroutines.suspendCancellableCoroutine
import okhttp3.Call
import okhttp3.Callback
import okhttp3.Response

/** Small, cancellable HTTPS operation shared by Steam CDN manifest and chunk reads. */
internal class SteamCdnHttp(client: OkHttpClient) {
    private val client = client.newBuilder()
        .cache(null)
        .followRedirects(false)
        .followSslRedirects(false)
        .build()

    suspend fun request(
        url: HttpUrl, limit: Int, stats: SteamDownloadStats? = null, head: Boolean = false
    ): ByteArray {
        require(url.isHttps) { "Steam CDN 请求必须使用 HTTPS" }
        require(limit >= 0) { "响应大小上限无效" }
        val request = Request.Builder().url(url).method(if (head) "HEAD" else "GET", null).build()
        return suspendCancellableCoroutine { continuation ->
            val call = client.newCall(request)
            call.timeout().timeout(if (head) 4 else 25, TimeUnit.SECONDS)
            continuation.invokeOnCancellation { call.cancel() }
            call.enqueue(object : Callback {
                override fun onFailure(call: Call, e: IOException) {
                    if (continuation.isActive) continuation.resumeWithException(e)
                }

                override fun onResponse(call: Call, response: Response) {
                    try {
                        val bytes = response.use {
                            if (head) {
                                if (it.code !in 200..299) throw SteamCdnFailure.http(it.code)
                                ByteArray(0)
                            } else {
                                if (it.code != 200) throw SteamCdnFailure.http(it.code)
                                val body = it.body
                                if (body.contentLength() > limit) {
                                    throw SteamCdnFailure(SteamDiagnostics.Issue.TOO_LARGE)
                                }
                                val input = stats?.network(body.byteStream()) ?: body.byteStream()
                                input.readSteamBounded(limit)
                            }
                        }
                        if (continuation.isActive) continuation.resume(bytes)
                    } catch (error: Exception) {
                        if (continuation.isActive) continuation.resumeWithException(error)
                    }
                }
            })
        }
    }
}

/** Read at most [limit] bytes, probing one extra byte to detect an unknown-length overflow. */
internal fun InputStream.readSteamBounded(limit: Int): ByteArray {
    require(limit >= 0) { "响应大小上限无效" }
    // Chunks have an exact (and small) compressed length. Don't copy them twice
    // or allocate a full manifest-sized buffer for small files.
    if (limit <= 2 * 1024 * 1024) {
        val bytes = ByteArray(limit)
        var offset = 0
        while (offset < limit) {
            val count = read(bytes, offset, limit - offset)
            if (count < 0) return bytes.copyOf(offset)
            offset += count
        }
        if (read() != -1) throw SteamCdnFailure(SteamDiagnostics.Issue.TOO_LARGE)
        return bytes
    }
    val result = ByteArrayOutputStream(minOf(limit, 64 * 1024))
    val buffer = ByteArray(64 * 1024)
    var size = 0
    while (true) {
        val remaining = limit - size
        val requested = if (remaining >= buffer.size) buffer.size else remaining + 1
        val count = read(buffer, 0, requested)
        if (count < 0) return result.toByteArray()
        if (count == 0) continue
        if (count > remaining) throw SteamCdnFailure(SteamDiagnostics.Issue.TOO_LARGE)
        result.write(buffer, 0, count)
        size += count
    }
}
