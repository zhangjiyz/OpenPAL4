package org.pal4.port

import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.security.MessageDigest
import java.util.zip.ZipFile

class HdUiResourcesTest {
    @get:Rule val workspace = TemporaryFolder()
    private val root get() = File(workspace.root.canonicalFile, "PAL4")
    private val progress = SteamProgress { _, _, _ -> }
    private val text = "sample"
    private val digest = SteamPackage.hex(MessageDigest.getInstance("SHA-256").digest(text.toByteArray()))
    private val items = SteamPackage.uiIndex("6\t$digest\t0\tlayouts/MainWindow.rml\n6\t$digest\t0\tother.txt\n".toByteArray())
    private fun write(name: String, value: String = text) = File(root, name).apply {
        parentFile!!.mkdirs()
        writeText(value)
    }

    @Test fun verifiedUiRequiresNeitherGameFilesNorNetwork() = runBlocking {
        items.forEach { write(it.name) }
        write(SteamPackage.UI + "custom.txt", "mod")
        assertNull(HdUiResources.resolve(root, items, progress) { error("network request") })
    }

    @Test fun freshInstallAndMissingMemberUseOneArchive() = runBlocking {
        var requests = 0
        repeat(2) {
            val plan = HdUiResources.resolve(root, items, progress) { requests++; File(root, "ui.zip") }
            assertEquals(items, plan!!.members)
            write(items.first().name)
        }
        assertEquals(2, requests)
    }

    @Test fun sameSizeMismatchIsBackedUpAndOriginalRestoredOnFailure() = runBlocking {
        val changed = write(items.first().name, "broken")
        val same = write(items.last().name)
        val custom = write(SteamPackage.UI + "custom.txt", "mod")
        val plan = HdUiResources.resolve(root, items, progress) { File(root, "ui.zip") }!!
        try {
            plan.withBackup(root) {
                assertFalse(changed.exists())
                assertTrue(same.exists())
                throw IOException("import failed")
            }
        } catch (_: IOException) { }
        assertEquals("broken", changed.readText())
        plan.withBackup(root) { write(items.first().name) }
        assertEquals("broken", File(plan.backup, "layouts/MainWindow.rml").readText())
        assertEquals("mod", custom.readText())
        assertNull(HdUiResources.resolve(root, items, progress) { error("download after repair") })
    }

    @Test fun failureBeforeInstallLeavesConflictsInPlace() = runBlocking {
        val existing = write(items.first().name, "broken")
        try {
            HdUiResources.resolve(root, items, progress) { throw IOException("offline") }
            fail("missing download failure")
        } catch (_: IOException) { }
        assertEquals("broken", existing.readText())
    }

    @Test fun previousReleaseCanReuseEveryInstalledMember() = runBlocking {
        val apk = System.getenv("PAL4_TEST_PREVIOUS_ANDROID_APK")
        org.junit.Assume.assumeNotNull(apk)
        val assets = File(checkNotNull(System.getenv("PAL4_TEST_HD_INDEX")))
        val index = assets.readBytes()
        ZipFile(apk).use { previous ->
            assertArrayEquals(index, previous.getInputStream(previous.getEntry("assets/steam/ui.tsv")).use { it.readBytes() })
            val archive = workspace.newFile("previous.zip")
            previous.getInputStream(previous.getEntry("assets/steam/ui.zip")).use { source ->
                archive.outputStream().use { source.copyTo(it) }
            }
            ZipFile(archive).use { zip ->
                for (entry in zip.entries()) {
                    val target = File(root, SteamPackage.UI + entry.name)
                    require(target.canonicalFile.toPath().startsWith(root.toPath()))
                    target.parentFile!!.mkdirs()
                    zip.getInputStream(entry).use { source -> target.outputStream().use { source.copyTo(it) } }
                }
            }
        }
        val deployed = SteamPackage.uiIndex(index)
        assertTrue(deployed.isNotEmpty())
        assertNull(HdUiResources.resolve(root, deployed, progress) { error("0.1.32 must not redownload") })
    }
}
