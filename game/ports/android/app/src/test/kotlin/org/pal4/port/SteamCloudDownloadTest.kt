package org.pal4.port

import `in`.dragonbra.javasteam.protobufs.steamclient.SteammessagesCloudSteamclient.CCloud_ClientFileDownload_Response
import com.google.protobuf.ByteString
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.security.MessageDigest
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import org.junit.Assert.*
import org.junit.Test

class SteamCloudDownloadTest {
    private val data = "steam save test".toByteArray()
    private val sha = MessageDigest.getInstance("SHA-1").digest(data)

    private fun zip(vararg contents: ByteArray): ByteArray {
        val result = ByteArrayOutputStream()
        ZipOutputStream(result).use { zip ->
            contents.forEachIndexed { i, bytes ->
                zip.putNextEntry(ZipEntry("$i"))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        return result.toByteArray()
    }

    private fun check(content: ByteArray, compressed: Boolean, size: Long = data.size.toLong(), hash: ByteArray = sha): ByteArray {
        val result = ByteArrayOutputStream()
        SteamCloudDownload.copyVerified(ByteArrayInputStream(content), result, compressed, size, hash)
        return result.toByteArray()
    }

    private fun rejects(action: () -> Unit) {
        try { action(); fail("Expected IOException") } catch (_: IOException) { }
    }

    @Test fun prefixesAndAllowedNames() {
        assertEquals("%GameInstall%save\\0001.DAT", SteamCloudDownload.remoteName("%GameInstall%save\\", "0001.DAT"))
        assertEquals("1.dat", SteamCloudDownload.localName("%GameInstall%save\\0001.DAT"))
        assertEquals("2.jpeg", SteamCloudDownload.localName("save/0002.jpeg"))
        assertEquals("9999.bmp", SteamCloudDownload.localName("%GameInstall%/save/9999.bmp"))
        assertEquals("save/1.png", SteamCloudDownload.remoteName("save", "1.png"))
        for (name in listOf("save/../1.dat", "save/10000.dat", "/save/1.dat", "%Other%save/1.dat", "save/1.dat/x")) {
            assertNull(SteamCloudDownload.localName(name))
        }
    }

    @Test fun verifiesRawAndSingleZip() {
        assertArrayEquals(data, check(data, false))
        assertArrayEquals(data, check(zip(data), true))
    }

    @Test fun rejectsCorruptionAndBadArchives() {
        rejects { check(data, false, hash = ByteArray(20)) }
        rejects { check(data, false, size = data.size.toLong() - 1) }
        rejects { check("not a zip".toByteArray(), true) }
        rejects { check(zip(data, data), true) }
    }

    @Test fun optionalResponseFieldsAndConflicts() {
        val response = CCloud_ClientFileDownload_Response.newBuilder()
            .setUseHttps(true).setFileSize(data.size)
        assertEquals(data.size.toLong(), SteamCloudDownload.validateDownloadInfo(response, data.size.toLong(), sha))
        response.setShaFile(ByteString.copyFrom(ByteArray(20)))
        rejects { SteamCloudDownload.validateDownloadInfo(response, data.size.toLong(), sha) }
        response.clearShaFile().setRawFileSize(data.size + 1)
        rejects { SteamCloudDownload.validateDownloadInfo(response, data.size.toLong(), sha) }
        response.clearRawFileSize().setEncrypted(true)
        rejects { SteamCloudDownload.validateDownloadInfo(response, data.size.toLong(), sha) }
        response.setEncrypted(false).clearFileSize()
        rejects { SteamCloudDownload.validateDownloadInfo(response, data.size.toLong(), sha) }
    }
}
