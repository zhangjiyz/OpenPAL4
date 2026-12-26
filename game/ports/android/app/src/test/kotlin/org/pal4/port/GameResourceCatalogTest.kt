package org.pal4.port

import java.io.IOException
import org.junit.Assert.*
import org.junit.Test

class GameResourceCatalogTest {
    // Synthetic names only: these tests do not imply a working platform login or CDN.
    private val paths = List(12) { "GameData/Root$it.CPK" } +
        List(73) { "GameData/PALWorld/CombatWorld/M$it.cpk" } +
        listOf("GameData/Common/map.hnt", "GameData/cursor/1.cur", "GameData/Music/1.smp",
            "GameData/PALSound/1.wav")

    private fun select(names: List<String>, link: String? = null) =
        GameResourceCatalog.select(names, { it }) { it != link }

    @Test fun mapsWindowsAndArchiveNamesToSameGameTreeWithoutImportingExecutablesOrSaves() {
        val catalog = select(paths + listOf("PAL4.exe", "gamedata/Common/game.dll", "save/1.dat"))
        val windows = select(paths.map { it.replace('/', '\\') })
        assertEquals(89, catalog.size)
        assertEquals(catalog.keys, windows.keys)
        assertEquals("GameData\\Root0.CPK", windows["gamedata/root0.cpk"])
        assertEquals("GameData/PALWorld/CombatWorld/M0.cpk", catalog["gamedata/PALWorld/CombatWorld/M0.cpk"])
    }

    @Test fun rejectsLinksAndConflictingSubtreesInEitherOrder() {
        assertThrows(IOException::class.java) { select(paths, paths.last()) }
        val child = "gamedata/PALSound/1.wav/inner.wav"
        assertThrows(IOException::class.java) { select(paths + child) }
        assertThrows(IOException::class.java) { select(listOf(child) + paths) }
        assertThrows(IOException::class.java) { select(paths + "gamedata/PALWorld/combatworld/other/M0.cpk") }
    }

    @Test fun checksIdentityNotJustCountAgainstBundledIndex() {
        val digest = "a".repeat(64)
        val index = paths.filter { it.endsWith(".cpk", true) }
            .joinToString("\n") { "$digest  " + it.lowercase() }
        val expected = GameResourceCatalog.readStockCpks(index.byteInputStream())
        val names = select(paths).keys
        GameResourceCatalog.checkStockPaths(names, expected.keys)
        assertThrows(IllegalArgumentException::class.java) {
            GameResourceCatalog.checkStockPaths(names - "gamedata/root0.cpk" + "gamedata/extra.cpk", expected.keys)
        }
        assertThrows(IllegalArgumentException::class.java) {
            GameResourceCatalog.readStockCpks((index + "\n$digest  gamedata/ROOT0.cpk").byteInputStream())
        }
        assertThrows(IllegalArgumentException::class.java) {
            GameResourceCatalog.readStockCpks(index.substringAfter('\n').byteInputStream())
        }
    }
}
