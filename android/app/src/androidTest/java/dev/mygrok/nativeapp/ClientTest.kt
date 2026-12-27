package dev.mygrok.nativeapp

import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import org.json.JSONObject
import org.junit.*

class ClientTest {
    @get:Rule val ui = createAndroidComposeRule<MainActivity>()

    @Test fun addAccountUsingNativeStorage() {
        ui.waitUntil(15000) {
            ui.onAllNodes(hasText("添加账号") and isEnabled()).fetchSemanticsNodes().isNotEmpty()
        }
        ui.onNodeWithText("添加账号").assertIsEnabled().performClick()
        ui.onNodeWithText("账号名称").performTextInput("Testing")
        ui.onNodeWithText("API Key").performTextInput("test-fixture")
        ui.onNodeWithText("保存账号").performScrollTo().performClick()
        ui.waitUntil(15000) {ui.onAllNodesWithText("Testing").fetchSemanticsNodes().isNotEmpty()}
        val b = Bridge {}
        val id = "local".encodeToByteArray()
        val raw = "test-fixture".encodeToByteArray()
        val sealed = b.vault(true, id, raw)
        Assert.assertArrayEquals(raw, b.vault(false, id, sealed))
        val path = ui.activity.noBackupFilesDir.resolve("chat.db").path.encodeToByteArray()
        val export = b.invoke(path, """{"op":"export"}""".encodeToByteArray())!!.decodeToString()
        Assert.assertFalse(export.contains("test-fixture"))
        val file = JSONObject(export).getJSONObject("backup")
        val restore = b.invoke(path, ("IMPORT\n" + file.toString()).encodeToByteArray())!!
        val profiles = JSONObject(restore.decodeToString()).getJSONArray("accounts")
        Assert.assertEquals(2, profiles.length())
        Assert.assertTrue(profiles.getJSONObject(0).getBoolean("ready"))
        Assert.assertFalse(profiles.getJSONObject(1).getBoolean("ready"))
        Assert.assertEquals(1, JSONObject(export).getJSONObject("backup").getJSONArray("accounts").length())
    }
}
