package dev.mygrok.nativeapp

import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

class Bridge(private val onText: (String) -> Unit) {
    companion object {
        init { System.loadLibrary("client") }
    }
    fun invoke(path: ByteArray, command: ByteArray, files: Array<ByteArray> = emptyArray()): ByteArray? =
        dispatch(path,command,files)
    private external fun dispatch(path: ByteArray, command: ByteArray, files: Array<ByteArray>): ByteArray?
    external fun previewSample(width: Int, height: Int): Int
    external fun syncHistory(path: ByteArray, owner: ByteArray, chat: ByteArray, fd: Int): ByteArray?
    external fun cancel()
    var openBrowser: ((String) -> Unit)? = null
    fun browser(bytes: ByteArray) { checkNotNull(openBrowser)(bytes.decodeToString()) }
    fun delta(bytes: ByteArray) = onText(bytes.decodeToString())

    fun vault(seal: Boolean, owner: ByteArray, input: ByteArray): ByteArray {
        val alias = "mygrok.v1"
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        val key = store.getKey(alias, null) as? SecretKey ?: run {
            check(seal)
            KeyGenerator.getInstance("AES", "AndroidKeyStore").apply {
                init(KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                    .setKeySize(256).build())
            }.generateKey()
        }
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        if (seal) {
            cipher.init(Cipher.ENCRYPT_MODE, key)
            cipher.updateAAD(owner)
            return cipher.iv + cipher.doFinal(input)
        }
        require(input.size >= 28)
        cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, input, 0, 12))
        cipher.updateAAD(owner)
        return cipher.doFinal(input, 12, input.size - 12)
    }
}
