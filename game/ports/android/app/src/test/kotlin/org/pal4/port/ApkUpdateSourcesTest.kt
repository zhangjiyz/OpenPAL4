package org.pal4.port

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Test

class ApkUpdateSourcesTest {
    @Test fun apkRoutesAreSpecificToThePort() {
        if (BuildConfig.APPLICATION_ID.startsWith("org.pal4.port.dual")) {
            val root = "https://cnb.cool/PalmMuse/OpenPAL4DS/-/"
            val tag = "android-ds-v0.2.0-c44"
            val file = "OpenPAL4-Android-DS-0.2.0-c44.apk"
            assertEquals("android-ds", BuildConfig.UPDATE_CHANNEL)
            assertArrayEquals(arrayOf(root + "git/raw/updates/android-ds.json"), ApkUpdateSources.manifests())
            assertArrayEquals(arrayOf(root + "git/raw/dev/launcher/versions/android-ds-notes.txt"), ApkUpdateSources.notes())
            assertArrayEquals(arrayOf(root + "releases/download/$tag/$file"), ApkUpdateSources.assets(tag, file))
        } else {
            assertEquals("android-release", BuildConfig.UPDATE_CHANNEL)
            assertArrayEquals(UpdateSources.manifests("android-release"), ApkUpdateSources.manifests())
            assertArrayEquals(UpdateSources.notes(), ApkUpdateSources.notes())
            assertArrayEquals(UpdateSources.assets("tag", "file"), ApkUpdateSources.assets("tag", "file"))
        }
    }
}
