package org.pal4.port

import `in`.dragonbra.javasteam.types.FileData
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.security.MessageDigest

class SteamResourcePlanTest {
    @get:Rule val workspace = TemporaryFolder()
    private val cpk = "gamedata/database.cpk"
    private val audio = "gamedata/PALSound/1.wav"
    private val bytes = ByteArray(320000) { it.toByte() }
    private val files = listOf(cpk, audio).associateWith {
        FileData(fileName = it, totalSize = bytes.size.toLong(),
            fileHash = MessageDigest.getInstance("SHA-1").digest(bytes))
    }
    private val expected = mapOf(cpk to SteamPackage.hex(MessageDigest.getInstance("SHA-256").digest(bytes)))
    private val requested = mutableListOf<String>()
    private val root get() = workspace.root.canonicalFile
    private fun populate(vararg names: String) {
        for (name in names) File(root, name).apply { parentFile!!.mkdirs(); writeBytes(bytes) }
    }

    private fun runPlan(ready: Boolean = true, cpks: Map<String, String> = expected) = runBlocking {
        SteamResourcePlan.prepare(root, files, cpks, SteamProgress { _, n, _ -> assertTrue(n < 100) },
            ready = { ready }) { requested.addAll(it.keys) }
    }

    @Test fun verifiedInstallNeverCallsDownloaderOrImporter() {
        populate(cpk, audio)
        val plan = runPlan()
        assertTrue(plan.skipInstall)
        assertEquals(files.keys, plan.installed)
        assertTrue(requested.isEmpty())
    }

    @Test fun incompletePublicationCanFinishFromVerifiedFilesWithoutDownload() {
        populate(cpk, audio)
        assertFalse(runPlan(ready = false).skipInstall)
        assertTrue(requested.isEmpty())
    }

    @Test fun partialInstallFetchesOnlyMissingEntries() {
        populate(cpk)
        val plan = runPlan()
        assertFalse(plan.skipInstall)
        assertEquals(setOf(cpk), plan.installed)
        assertEquals(listOf(audio), requested)
    }

    @Test fun newInstallNeedsWholeManifest() {
        val plan = runPlan()
        assertFalse(plan.skipInstall)
        assertEquals(files.keys, requested.toSet())
    }

    @Test fun modifiedFileOfSameLengthIsNotAcceptedOrOverwritten() {
        populate(cpk, audio)
        val changed = bytes.reversedArray()
        File(root, audio).writeBytes(changed)
        assertThrows(IOException::class.java) { runPlan() }
        assertArrayEquals(changed, File(root, audio).readBytes())
        assertTrue(requested.isEmpty())
    }

    @Test fun matchingSteamHashDoesNotOverrideOriginalCpkCheck() {
        populate(cpk, audio)
        assertThrows(IOException::class.java) { runPlan(cpks = mapOf(cpk to "0".repeat(64))) }
        assertTrue(requested.isEmpty())
    }
}
