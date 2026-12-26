package org.pal4.port

import java.io.IOException
import java.io.InputStream

/** Validate game-relative paths independently of Steam's chunk metadata. */
internal object GameResourceCatalog {
    private const val CPK_COUNT = 85
    private val extensions = mapOf(
        "Common" to setOf("hnt"), "cursor" to setOf("cur", "curx", "ani", "ico"),
        "Music" to setOf("smp"), "PALSound" to setOf("mp3", "wav"), "PALWorld" to setOf("cpk"),
    )
    private val part = Regex("[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,254}")

    fun readStockCpks(input: InputStream): Map<String, String> {
        val result = linkedMapOf<String, String>()
        val pattern = Regex("([0-9a-f]{64})  (gamedata/[^\\r\\n]+\\.cpk)")
        input.bufferedReader(Charsets.UTF_8).useLines { lines ->
            lines.forEach { line ->
                val match = pattern.matchEntire(line) ?: throw IOException("原版 CPK 校验清单无效")
                val path = match.groupValues[2].lowercase()
                require(result.put(path, match.groupValues[1]) == null) { "原版 CPK 清单重复：$path" }
            }
        }
        require(result.size == CPK_COUNT) { "原版 CPK 清单不完整" }
        return result
    }

    fun checkStockPaths(names: Collection<String>, expected: Set<String>) {
        val cpks = names.filter { it.endsWith(".cpk", true) }.map { it.lowercase() }
        require(cpks.size == expected.size && cpks.toSet() == expected && cpks.isNotEmpty()) {
            "游戏版本与原版资源清单不符"
        }
    }

    // Callers omit directory records and identify non-regular entries before download.
    fun <T> select(files: Collection<T>, pathOf: (T) -> String, isRegular: (T) -> Boolean): Map<String, T> {
        val hasSound = files.any { pathOf(it).replace('\\', '/').startsWith("gamedata/PALSound/", true) }
        val seen = hashSetOf<String>()
        val directories = mutableMapOf<String, String>()
        val result = linkedMapOf<String, T>()
        fun invalid(): Nothing = throw IOException("游戏资源清单不完整或路径异常")
        for (file in files) {
            val path = pathOf(file).replace('\\', '/')
            val parts = when {
                path.startsWith("gamedata/", true) -> path.split('/').drop(1)
                !hasSound && path.startsWith("gamepatch/gamedata/PALSound/", true) -> path.split('/').drop(2)
                else -> continue
            }
            val ext = parts.last().substringAfterLast('.', "").lowercase()
            val name = if (parts.size == 1 && ext == "cpk") {
                parts.first().lowercase()
            } else {
                val dir = extensions.keys.find { it.equals(parts.first(), true) } ?: continue
                if (parts.size < 2 || ext !in extensions.getValue(dir)) continue
                dir + "/" + parts.drop(1).joinToString("/")
            }
            if (!isRegular(file) || path.length > 1024 || parts.any { !part.matches(it) || it.endsWith('.') } ||
                !seen.add(name.lowercase())) invalid()
            // A manifest may list a file and a child of that file, in either order.
            var slash = name.indexOf('/')
            while (slash >= 0) {
                val prefix = name.substring(0, slash)
                val prior = directories.getOrPut(prefix.lowercase()) { prefix }
                if (prior != prefix) invalid()
                slash = name.indexOf('/', slash + 1)
            }
            result["gamedata/$name"] = file
        }
        if (seen.count { it.endsWith(".cpk") } != CPK_COUNT || directories.keys.any { it in seen } ||
            extensions.keys.any { it.lowercase() !in directories }) invalid()
        return result
    }
}
