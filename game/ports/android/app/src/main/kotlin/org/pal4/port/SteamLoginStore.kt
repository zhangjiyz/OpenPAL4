package org.pal4.port

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.AtomicFile
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.io.IOException
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/** Stores only an explicitly remembered Steam refresh token, outside Android backups.
 * The Keystore key is non-exportable. A lost key or invalid file invalidates the login.
 * All methods perform disk/Keystore operations and must run off the UI thread.
 */
internal class SteamLoginStore(context: Context) {
    class Login(val account: String, val token: String)

    private val file = AtomicFile(File(context.noBackupFilesDir, "steam-login-v1.bin"))
    private val alias = "org.pal4.port.steam-login-v1"
    private val magic = byteArrayOf(0x50, 0x34, 0x53, 0x01)
    private val limit = 64 * 1024

    private fun keys(): KeyStore = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }

    private fun key(create: Boolean): SecretKey? {
        val store = keys()
        val existing = store.getKey(alias, null)
        if (existing != null) return existing as? SecretKey ?: throw IOException("登录密钥无效")
        if (!create) return null
        val generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore")
        generator.init(KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setRandomizedEncryptionRequired(true)
            .build())
        return generator.generateKey()
    }

    /** Returns null if nothing is saved, the key is unavailable, or authentication fails. */
    fun load(): Login? {
        return try {
            val secret = key(false) ?: return null
            val encrypted = file.openRead().use { input ->
                val bytes = ByteArrayOutputStream()
                val buffer = ByteArray(4096)
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    if (n == 0) continue
                    if (bytes.size() + n > limit) return null
                    bytes.write(buffer, 0, n)
                }
                bytes.toByteArray()
            }
            if (encrypted.size < magic.size + 12 + 16 || !encrypted.copyOfRange(0, magic.size).contentEquals(magic)) return null
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(Cipher.DECRYPT_MODE, secret, GCMParameterSpec(128, encrypted, magic.size, 12))
            cipher.updateAAD(magic)
            val plain = cipher.doFinal(encrypted, magic.size + 12, encrypted.size - magic.size - 12)
            try {
                DataInputStream(ByteArrayInputStream(plain)).use { data ->
                    val account = data.readUTF()
                    val token = data.readUTF()
                    if (data.available() != 0 || account.isBlank() || token.isBlank()) null else Login(account, token)
                }
            } finally { plain.fill(0) }
        } catch (_: Exception) {
            null
        }
    }

    /** Replaces the previous login atomically; failures never include secret content. */
    @Throws(IOException::class)
    fun save(login: Login) {
        var stream: java.io.FileOutputStream? = null
        try {
            require(login.account.isNotBlank() && login.token.isNotBlank())
            val plain = ByteArrayOutputStream().also { bytes ->
                DataOutputStream(bytes).use { data -> data.writeUTF(login.account); data.writeUTF(login.token) }
            }.toByteArray()
            require(plain.size <= limit - magic.size - 12 - 16)
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(Cipher.ENCRYPT_MODE, requireNotNull(key(true)))
            require(cipher.iv.size == 12)
            cipher.updateAAD(magic)
            val encrypted = try { cipher.doFinal(plain) } finally { plain.fill(0) }
            stream = file.startWrite()
            stream.write(magic)
            stream.write(cipher.iv)
            stream.write(encrypted)
            file.finishWrite(stream)
            stream = null
            // AtomicFile may only log a failed rename. Don't claim the login was saved unless it reads back.
            val persisted = load()
            if (persisted?.account != login.account || persisted.token != login.token) throw IOException()
        } catch (_: Exception) {
            if (stream != null) try { file.failWrite(stream) } catch (_: Exception) {}
            throw IOException("无法安全保存 Steam 登录信息。")
        }
    }

    /** Removes both the encrypted entry and its Keystore key. */
    @Throws(IOException::class)
    fun clear() {
        try {
            file.delete()
            keys().deleteEntry(alias)
            if (file.baseFile.exists()) throw IOException()
        } catch (_: Exception) {
            throw IOException("无法清除 Steam 登录信息。")
        }
    }
}
