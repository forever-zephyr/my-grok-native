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
        ui.onNodeWithText("grok-4.7", substring = true).performClick()
        ui.onNodeWithText("收藏").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("取消收藏").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("搜索或输入模型 ID").performTextInput("model-new")
        ui.onNodeWithText("使用输入的 ID").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("model-new  ·  直连 ▾").fetchSemanticsNodes().isNotEmpty() }
        val b = Bridge {}
        val id = "local".encodeToByteArray()
        val raw = "test-fixture".encodeToByteArray()
        val sealed = b.vault(true, id, raw)
        Assert.assertArrayEquals(raw, b.vault(false, id, sealed))
        val path = ui.activity.noBackupFilesDir.resolve("chat.db").path.encodeToByteArray()
        val export = b.invoke(path, """{"op":"export"}""".encodeToByteArray())!!.decodeToString()
        Assert.assertFalse(export.contains("test-fixture"))
        val file = JSONObject(export).getJSONObject("backup")
        val profile = file.getJSONArray("accounts").getJSONObject(0)
        Assert.assertEquals("grok-4.7", profile.getJSONArray("favorites").getString(0))
        Assert.assertEquals("model-new", profile.getString("model"))
        val restore = b.invoke(path, ("IMPORT\n" + file.toString()).encodeToByteArray())!!
        val profiles = JSONObject(restore.decodeToString()).getJSONArray("accounts")
        Assert.assertEquals(2, profiles.length())
        Assert.assertTrue(profiles.getJSONObject(0).getBoolean("ready"))
        Assert.assertFalse(profiles.getJSONObject(1).getBoolean("ready"))
        Assert.assertEquals(1, JSONObject(export).getJSONObject("backup").getJSONArray("accounts").length())
        val exportCmd = JSONObject().put("op","export").put("password","temporary-test-fixture")
        val encrypted = b.invoke(path, ("FILE\n" + exportCmd).encodeToByteArray())!!
        Assert.assertEquals(0, encrypted.first().toInt())
        val contents = encrypted.decodeToString(1)
        Assert.assertFalse(contents.contains("Testing"))
        Assert.assertEquals("my-grok-encrypted", JSONObject(contents).getString("format"))
        val imported = b.invoke(path, ("LOCKED\ntemporary-test-fixture\n" + contents).encodeToByteArray())!!
        Assert.assertEquals(4, JSONObject(imported.decodeToString()).getJSONArray("accounts").length())
    }
}
