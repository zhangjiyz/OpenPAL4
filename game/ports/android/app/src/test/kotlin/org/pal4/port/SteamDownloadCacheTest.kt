package org.pal4.port

import `in`.dragonbra.javasteam.types.ChunkData
import `in`.dragonbra.javasteam.types.FileData
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.security.MessageDigest

class SteamDownloadCacheTest {
    @get:Rule val workspace = TemporaryFolder()
    private val path = "gamedata/test.cpk"
    private val bytes = "abcdefghijkl".toByteArray()
    private fun hash(data: ByteArray) = MessageDigest.getInstance("SHA-1").digest(data)
    private fun block(offset: Long) = bytes.copyOfRange(offset.toInt(), offset.toInt() + 4)
    private val file = FileData(fileName = path, totalSize = 12, fileHash = hash(bytes),
        chunks = mutableListOf(0L, 4L, 8L).mapTo(mutableListOf()) {
            ChunkData(chunkID = hash(block(it)), offset = it, uncompressedLength = 4)
        })

    @Test fun switchesVolumesAndResumesTruncatedLegacyFile() = runBlocking {
        val internal = workspace.newFolder("internal")
        val sd = workspace.newFolder("sd")
        val part = File(internal, "steam-782365.part").apply { writeBytes(bytes.copyOf(10)) }
        val output = File(sd, path).apply { checkNotNull(parentFile).mkdirs() }
        val requested = mutableListOf<Long>()
        var progress = 0L
        var fresh = 0L
        SteamDownloadCache(sd, internal, listOf(file)).receive(path, file, { size, downloaded ->
            progress += size
            if (downloaded) fresh += size
        }) {
            requested.add(it.offset)
            block(it.offset)
        }
        assertEquals(listOf(8L), requested)
        assertEquals(12L, progress)
        assertEquals(4L, fresh)
        assertArrayEquals(bytes, output.readBytes())
        assertFalse(part.exists())
    }

    @Test fun corruptChunkAndRetryKeepVerifiedProgress() {
        val internal = workspace.newFolder("internal")
        val sd = workspace.newFolder("sd")
        val prior = File(internal, path).apply { checkNotNull(parentFile).mkdirs(); writeBytes("abcdXXXXijkl".toByteArray()) }
        val output = File(sd, path).apply { checkNotNull(parentFile).mkdirs() }
        val requested = mutableListOf<Long>()
        assertThrows(IOException::class.java) {
            runBlocking {
                SteamDownloadCache(sd, internal, listOf(file)).receive(path, file, { _, _ -> }) {
                    requested.add(it.offset)
                    throw IOException("cancel")
                }
            }
        }
        assertTrue(prior.isFile)
        assertFalse(output.exists())
        assertEquals(listOf(4L), requested)
        requested.clear()
        runBlocking {
            SteamDownloadCache(sd, null, listOf(file)).receive(path, file, { _, _ -> }) {
                requested.add(it.offset)
                block(it.offset)
            }
        }
        assertEquals(listOf(4L, 8L), requested)
        assertArrayEquals(bytes, output.readBytes())
    }

    @Test fun reusesCompleteFileFromOtherVolumeWithoutDownloading() = runBlocking {
        val old = workspace.newFolder("old")
        val dest = workspace.newFolder("new")
        File(old, path).apply { checkNotNull(parentFile).mkdirs(); writeBytes(bytes) }
        val output = File(dest, path).apply { checkNotNull(parentFile).mkdirs() }
        SteamDownloadCache(dest, old, listOf(file)).receive(path, file, { _, downloaded ->
            assertFalse(downloaded)
        }) { error("unexpected download") }
        assertArrayEquals(bytes, output.readBytes())
    }
}
