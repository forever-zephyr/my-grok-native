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
        ui.onNodeWithText("v${BuildConfig.VERSION_NAME}").assertIsDisplayed()
        ui.onNodeWithText("添加账号").assertIsEnabled().performClick()
        ui.onNodeWithText("账号名称").performTextInput("Testing")
        ui.onNodeWithText("API Key").performTextInput("test-fixture")
        // An incomplete proxy is rejected by the shared parser before transport.
        ui.onNodeWithText("HTTP").performScrollTo().performClick()
        ui.onNodeWithText("测试连接并获取模型").performScrollTo().assertIsEnabled().performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("代理请填", substring = true).fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("知道了").performClick()
        ui.onNodeWithText("直连").performScrollTo().performClick()
        ui.onNodeWithText("保存账号").performScrollTo().performClick()
        ui.waitUntil(15000) {ui.onAllNodesWithText("Testing").fetchSemanticsNodes().isNotEmpty()}
        val client = ui.runOnIdle { androidx.lifecycle.ViewModelProvider(ui.activity)[Client::class.java] }
        ui.onNodeWithText("Testing").performClick()
        ui.onNodeWithText("WebDAV 同步").performScrollTo().performClick()
        ui.onNodeWithText("双向同步").performScrollTo().assertIsNotEnabled()
        ui.onNodeWithText("返回账号").performScrollTo().performClick()
        ui.onNodeWithText("仅导出配置").performScrollTo().performClick()
        ui.onNodeWithText("明文导出").assertIsEnabled()
        val password = ui.onNodeWithText("备份密码（可选）")
        password.performScrollTo().performTextInput("界".repeat(4))
        ui.onNodeWithText("12 / 256 个 UTF-8 字节").assertExists()
        val confirmation = ui.onNodeWithText("确认密码")
        confirmation.performScrollTo().performTextInput("different")
        ui.onNodeWithText("两次输入的密码不一致").assertExists()
        ui.onNodeWithText("加密导出").assertIsNotEnabled()
        password.performScrollTo().performTextClearance()
        ui.onNodeWithText("明文导出").assertIsNotEnabled()
        confirmation.performScrollTo().performTextClearance()
        ui.onNodeWithText("明文导出").assertIsEnabled()
        ui.onNodeWithText("取消").performClick()
        ui.onNodeWithText("外观与快捷开场").performScrollTo().performClick()
        ui.onNodeWithText("深色").performClick()
        ui.onNodeWithText("115%").performClick()
        ui.onNodeWithText("宽松行距").performScrollTo().performClick()
        ui.onNodeWithText("开场名称").performScrollTo().performTextReplacement("Translate")
        ui.onNodeWithText("开场内容").performScrollTo().performTextReplacement("Translate this")
        ui.onNodeWithText("保存偏好").performScrollTo().assertIsEnabled().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel.isEmpty() }
        ui.runOnIdle {
            val prefs = client.state.getJSONObject("preferences")
            Assert.assertEquals("dark", prefs.getString("theme"))
            Assert.assertEquals(115, prefs.getInt("size"))
            Assert.assertTrue(prefs.getBoolean("loose"))
        }
        ui.onNodeWithText("Translate").performScrollTo().performClick()
        ui.runOnIdle { Assert.assertEquals("Translate this", client.draft) }
        ui.onNodeWithText("Testing").performClick()
        ui.onNodeWithText("用量统计").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "usage" }
        ui.onNodeWithText("这个时段还没有记录").assertIsDisplayed()
        ui.onNodeWithText("近 30 天").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.usage.optInt("days") == 30 }
        ui.onNodeWithText("按日期").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.usage.optBoolean("daily") }
        ui.runOnIdle {
            Assert.assertEquals(30, client.usage.getInt("days"))
            Assert.assertEquals("Testing", client.usage.getString("name"))
            Assert.assertEquals("Translate this", client.draft)
        }
        ui.onNodeWithText("返回账号").performScrollTo().performClick()
        ui.onNodeWithText("外观与快捷开场").performClick()
        ui.onNodeWithText("还原外观与开场").performScrollTo().performClick()
        ui.onNodeWithText("确认还原").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel.isEmpty() }
        ui.runOnIdle {
            Assert.assertEquals("system", client.state.getJSONObject("preferences").getString("theme"))
            Assert.assertEquals("Translate this", client.draft)
            client.draft = ""
        }
        ui.onNodeWithText("默认设置").performClick()
        ui.onNodeWithText("系统提示词").performTextInput("Use plain language")
        ui.onNodeWithText("自动跟随新回复").performScrollTo().performClick()
        ui.onNodeWithText("保存设置").performScrollTo().assertIsDisplayed().assertIsEnabled().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() }
        ui.runOnIdle {
            Assert.assertEquals("", client.error)
            Assert.assertEquals("", client.panel)
            Assert.assertFalse(client.state.getBoolean("follow"))
            Assert.assertEquals("Use plain language", client.state.getJSONObject("context").getString("prompt"))
        }
        ui.onNodeWithText("保存设置").assertDoesNotExist()
        // Drive the same Compose state as the JNI stream without opening a connection.
        ui.runOnIdle {
            client.busy = "send"
            client.partial = "line\n".repeat(80)
        }
        ui.onNodeWithText("继续跟随").assertIsDisplayed().performClick()
        ui.runOnIdle { client.partial += "next\n".repeat(10) }
        ui.onNodeWithText("暂停跟随").assertIsDisplayed().performClick()
        ui.onNodeWithText("继续跟随").assertIsDisplayed()
        ui.runOnIdle {
            client.partial = ""
            client.busy = ""
        }
        ui.onNodeWithText("grok-4.7", substring = true).performClick()
        ui.onNodeWithText("收藏").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("取消收藏").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("搜索或输入模型 ID").performTextInput("model-new")
        ui.onNodeWithText("使用输入的 ID").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("model-new  ·  直连 ▾").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("联网与工具").performClick()
        ui.onNodeWithText("网页搜索").performClick()
        ui.onNodeWithText("完成").performScrollTo().performClick()
        ui.onNodeWithText("网页搜索").assertExists()
        ui.onNodeWithText("听写").assertIsEnabled()
        ui.onNodeWithText("发送").assertIsNotEnabled()
        ui.onNodeWithText("润色文字").performScrollTo().assertIsDisplayed().performClick()
        val starter = ui.runOnIdle { client.draft }
        Assert.assertTrue(starter.contains("原意"))
        ui.onNodeWithText("发送").assertIsEnabled()
        ui.onNodeWithText("制定计划").assertDoesNotExist()
        val png = java.io.ByteArrayOutputStream().use { output ->
            val bitmap = android.graphics.Bitmap.createBitmap(2, 1, android.graphics.Bitmap.Config.ARGB_8888)
            bitmap.eraseColor(android.graphics.Color.BLUE)
            Assert.assertTrue(bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, output))
            output.toByteArray()
        }
        ui.runOnIdle { client.files = listOf(Pick("photo.PNG", png)) }
        ui.onNodeWithText("预览 · photo.PNG").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithContentDescription("本机图片预览").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("2 × 1", substring = true).assertIsDisplayed()
        ui.onNodeWithText("关闭预览").performClick()
        ui.runOnIdle { Assert.assertArrayEquals(png, client.files.single().data) }
        ui.onNodeWithText("预览 · photo.PNG").performClick()
        ui.onNodeWithText("移除附件").performClick()
        ui.runOnIdle {
            Assert.assertTrue(client.files.isEmpty())
            client.files = listOf(Pick("broken.png", byteArrayOf(1, 2, 3)))
        }
        ui.onNodeWithText("预览 · broken.png").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("无法预览", substring = true).fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("移除附件").performClick()
        ui.runOnIdle {
            Assert.assertTrue(client.files.isEmpty())
            Assert.assertEquals(starter, client.draft)
            Assert.assertTrue("web_search" in client.tools)
            Assert.assertFalse(client.confirmUpload)
        }
        // A failed upload must still require a second, explicit attachment confirmation.
        ui.runOnIdle {
            client.files = listOf(Pick("notes.txt", "example".encodeToByteArray()))
            val task = command("send", client.owner, client.chat).put("text", client.draft).put("fork", client.fork)
            client.handleFailure(task, JSONObject().put("error", "网络超时").put("retryable", true))
        }
        ui.onNodeWithText("再次计费", substring = true).assertIsDisplayed()
        ui.onNodeWithText("重新发送").performClick()
        ui.onNodeWithText("向 Grok 发送附件？").assertIsDisplayed()
        ui.onNodeWithText("取消").performClick()
        ui.runOnIdle {
            Assert.assertEquals(starter, client.draft)
            Assert.assertEquals("notes.txt", client.files.single().name)
            Assert.assertTrue("web_search" in client.tools)
            Assert.assertEquals("", client.busy)
            Assert.assertNull(client.retry)
            client.files = emptyList()
        }
        val b = Bridge {}
        val id = "local".encodeToByteArray()
        val raw = "test-fixture".encodeToByteArray()
        val sealed = b.vault(true, id, raw)
        Assert.assertArrayEquals(raw, b.vault(false, id, sealed))
        val path = ui.activity.noBackupFilesDir.resolve("chat.db").path.encodeToByteArray()
        val view = JSONObject(b.invoke(path, """{"op":"view"}""".encodeToByteArray())!!.decodeToString())
        // Exercise JNI and the real loopback listener without opening a browser or exchanging a code.
        java.net.Socket().use { callback ->
            b.openBrowser = { url ->
                val auth = android.net.Uri.parse(url)
                check(auth.host == "auth.openai.com")
                val target = android.net.Uri.parse(checkNotNull(auth.getQueryParameter("redirect_uri")))
                check(target.host == "127.0.0.1" && target.path == "/auth/callback")
                val state = checkNotNull(auth.getQueryParameter("state"))
                callback.connect(java.net.InetSocketAddress("127.0.0.1", target.port), 2000)
                callback.soTimeout = 2000
                val request = "GET /auth/callback?error=access_denied&state=$state HTTP/1.1\r\nHost: 127.0.0.1:${target.port}\r\n\r\n"
                callback.getOutputStream().write(request.encodeToByteArray())
            }
            val login = """{"op":"loginGPT","name":"test","proxy":"","consent":true}"""
            val denied = JSONObject(b.invoke(path, login.encodeToByteArray())!!.decodeToString())
            Assert.assertTrue(denied.getString("error").contains("未完成授权"))
            Assert.assertTrue(callback.getInputStream().bufferedReader().readLine().contains("200 OK"))
        }
        b.openBrowser = null
        val invalid = JSONObject().put("op","send").put("owner",view.getString("owner"))
            .put("text","invalid file").put("files",org.json.JSONArray().put("bad.png"))
        val rejected = b.invoke(path,invalid.toString().encodeToByteArray(),arrayOf(byteArrayOf(1,2,3)))
        Assert.assertTrue(JSONObject(rejected!!.decodeToString()).getString("error").contains("扩展名"))
        val configFile = b.invoke(path, ("FILE\n" + """{"op":"export","config":true}""").encodeToByteArray())!!
        Assert.assertEquals(0.toByte(), configFile.first())
        val configText = configFile.decodeToString(1, configFile.size)
        Assert.assertFalse(configText.contains("test-fixture"))
        Assert.assertFalse(configText.contains("\"chats\""))
        val merged = b.invoke(path, ("IMPORT\n" + configText).encodeToByteArray())!!
        Assert.assertEquals(1, JSONObject(merged.decodeToString()).getJSONArray("accounts").length())
        val export = b.invoke(path, """{"op":"export"}""".encodeToByteArray())!!.decodeToString()
        Assert.assertFalse(export.contains("test-fixture"))
        Assert.assertFalse(export.contains(starter))
        val file = JSONObject(export).getJSONObject("backup")
        val profile = file.getJSONArray("accounts").getJSONObject(0)
        Assert.assertEquals("grok-4.7", profile.getJSONArray("favorites").getString(0))
        Assert.assertEquals("model-new", profile.getString("model"))
        Assert.assertEquals("Use plain language", profile.getJSONObject("context").getString("prompt"))
        val restore = b.invoke(path, ("IMPORT\n" + file.toString()).encodeToByteArray())!!
        val restored = JSONObject(restore.decodeToString())
        Assert.assertTrue(restored.getJSONObject("context").getBoolean("review"))
        val profiles = restored.getJSONArray("accounts")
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
        val chat = JSONObject("""{"title":"Notes","model":"model-new","turns":[{"q":"question","a":"**answer**","versions":{"a":{"selected":1,"items":[{"text":"Older reply"},{}]}}}]}""")
        val older = "Older reply\n\n|Item|Count|\n|---|---:|\n" +
            (1..11).joinToString("\n") { "|Tea $it|$it|" } + "\n\n~~~cpp\n  int n = 2;\n~~~"
        chat.getJSONArray("turns").getJSONObject(0).getJSONObject("versions")
            .getJSONObject("a").getJSONArray("items").getJSONObject(0).put("text", older)
        profile.getJSONArray("chats").put(chat)
        val withChat = JSONObject(b.invoke(path, ("IMPORT\n" + file).encodeToByteArray())!!.decodeToString())
        val pin = command("pin",withChat.getString("owner"),withChat.getJSONArray("chats").getJSONObject(0).getString("id"))
            .put("enabled",true)
        val pinned = JSONObject(b.invoke(path,pin.toString().encodeToByteArray())!!.decodeToString())
        Assert.assertTrue(pinned.getBoolean("pinned"))
        val transcript = command("transcript",pinned.getString("owner"),pinned.getString("chat"))
        val md = b.invoke(path,("FILE\n" + transcript).encodeToByteArray())!!
        Assert.assertEquals(0,md.first().toInt())
        Assert.assertEquals("# Notes\n\n## 我\n\nquestion\n\n## Grok\n\n**answer**\n\n",md.decodeToString(1))
        ui.runOnIdle {
            androidx.lifecycle.ViewModelProvider(ui.activity)[Client::class.java].view(
                pinned.getString("owner"),pinned.getString("chat"))
        }
        ui.waitUntil(15000) { ui.onAllNodesWithText("上一版").fetchSemanticsNodes().isNotEmpty() }
        ui.runOnIdle {
            Assert.assertEquals("", client.draft)
            client.draft = "private-draft"
            client.tools = setOf("web_search")
        }
        val currentName = ui.runOnIdle { client.current!!.getString("name") }
        ui.onNodeWithText(currentName).performClick()
        ui.onNodeWithText("导入备份").performScrollTo().performClick()
        ui.onNodeWithText("选择文件并预览").assertIsEnabled()
        ui.onNodeWithText("取消").performClick()
        ui.runOnIdle {
            Assert.assertEquals("", client.exportScope)
            Assert.assertTrue("web_search" in client.tools)
            Assert.assertEquals("private-draft", client.draft)
        }
        val search = ui.onNodeWithText("搜索账号、分组、备注、模型或连接方式")
        search.performScrollTo().performTextInput("no-match")
        ui.onNodeWithText("没有匹配的账号").assertExists()
        search.performTextReplacement("TESTING")
        ui.onNodeWithText("Testing").performScrollTo().performClick()
        ui.onNodeWithText("取消").performClick()
        ui.runOnIdle {
            Assert.assertEquals("private-draft", client.draft)
            Assert.assertTrue("web_search" in client.tools)
        }
        ui.onNodeWithText("Testing").performScrollTo().performClick()
        ui.onNodeWithText("继续切换").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.owner == view.getString("owner") }
        val reopened = JSONObject(b.invoke(path, command("view").toString().encodeToByteArray())!!.decodeToString())
        Assert.assertEquals(view.getString("owner"), reopened.getString("owner"))
        ui.runOnIdle {
            Assert.assertTrue(client.tools.isEmpty())
            Assert.assertEquals(starter, client.draft)
            client.view(pinned.getString("owner"), pinned.getString("chat"))
        }
        ui.waitUntil(15000) { client.busy.isEmpty() }
        ui.runOnIdle {
            Assert.assertEquals("private-draft", client.draft)
            client.draft = ""
        }
        ui.onNodeWithText("下一版").assertIsNotEnabled()
        ui.onNodeWithText("上一版").performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("Older reply").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("复制表格").performScrollTo().assertIsEnabled()
        ui.onNodeWithText("Tea 1").assertExists()
        ui.onNodeWithText("下一页").performScrollTo().assertIsDisplayed().performClick()
        ui.onNodeWithText("2 / 2").assertExists()
        // The app should reveal the new page without a second manual scroll.
        ui.waitUntil(5000) { ui.onNodeWithText("Tea 11").isDisplayed() }
        ui.onNodeWithText("Tea 11").assertIsDisplayed()
        ui.onNodeWithText("Count").assertIsDisplayed()
        ui.onNodeWithText("Tea 1").assertDoesNotExist()
        ui.onNodeWithText("上一页").performScrollTo().performClick()
        ui.waitUntil(5000) { ui.onNodeWithText("Tea 1").isDisplayed() }
        ui.onNodeWithText("1 / 2").assertExists()
        ui.onNodeWithText("Count").assertIsDisplayed()
        ui.onNodeWithText("Tea 11").assertDoesNotExist()
        ui.onNodeWithText("自动换行").performScrollTo().performClick()
        ui.onNodeWithText("横向滚动").assertExists()
        ui.onNodeWithText("复制整块").performScrollTo().performClick()
        ui.runOnIdle {
            val clip = ui.activity.getSystemService(android.content.ClipboardManager::class.java)?.primaryClip
            Assert.assertEquals("  int n = 2;\n", clip?.getItemAt(0)?.text?.toString())
            Assert.assertEquals(older, client.state.getJSONArray("turns").getJSONObject(0).getString("a"))
        }
        ui.onNodeWithText("下一版").performScrollTo().performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("回复 · 2 / 2").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("历史").performClick()
        ui.onNodeWithText("批量整理").performClick()
        ui.onNodeWithText("全选本页").performClick()
        ui.onNodeWithText("移动到…").assertIsEnabled().performClick()
        ui.onNodeWithText("新建并移动").performClick()
        ui.onNodeWithText("文件夹名称").performTextInput("Work")
        ui.onNodeWithText("保存文件夹").assertIsEnabled().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.optString("folder").length == 32 }
        ui.runOnIdle {
            Assert.assertEquals("Work", client.state.folderName())
            Assert.assertEquals(1, client.state.getJSONArray("folders").getJSONObject(0).getInt("count"))
            Assert.assertEquals(pinned.getString("chat"), client.chat)
        }
        ui.onNodeWithText("删除文件夹").performClick()
        ui.onNodeWithText("确认删除").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.optString("folder").isEmpty() }
        ui.onNodeWithText("Notes").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel.isEmpty() }
        ui.onNodeWithText("更多").performClick()
        ui.onNodeWithText("收藏回复").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.getJSONArray("turns").getJSONObject(0).optString("marks") == "a" }
        ui.onNodeWithText("历史").performClick()
        ui.onNodeWithText("消息收藏").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "index" }
        ui.onNodeWithText("回复 · Notes").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.optJSONObject("target")?.optString("side") == "a" }
        ui.onNodeWithText("已定位到回复", substring = true).assertExists()
        ui.onNodeWithText("对话设置").performClick()
        ui.onNodeWithText("对话目录").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "index" }
        ui.onNodeWithText("1  question").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.optJSONObject("target")?.optString("side") == "q" }
        ui.onNodeWithText("对话设置").performClick()
        ui.onNodeWithText("查找当前对话").performClick()
        ui.onNodeWithText("查找内容").performTextInput("answer")
        ui.onNodeWithText("查找").performScrollTo().assertIsEnabled().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.has("match") }
        ui.runOnIdle { Assert.assertEquals("a", client.state.getJSONObject("match").getString("side")) }
        ui.onNodeWithText("更早").assertIsNotEnabled()
        ui.onNodeWithText("回到最新").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && !client.state.has("match") }
        ui.onNodeWithText("更多").performClick()
        ui.onNodeWithText("删除此轮").performClick()
        ui.onNodeWithText("取消").performClick()
        ui.onNodeWithText("下一版").assertExists()
        ui.onNodeWithText("更多").performClick()
        ui.onNodeWithText("取消收藏回复").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.getJSONArray("turns").getJSONObject(0).optString("marks").isEmpty() }
        ui.runOnIdle { client.draft = "unsent" }
        ui.onNodeWithText("更多").performClick()
        ui.onNodeWithText("引用回复").performClick()
        val expected = "unsent\n\n> Grok：\n> **answer**\n\n"
        ui.waitUntil(15000) { client.busy.isEmpty() && client.draft == expected }
        ui.runOnIdle {
            val view = ui.activity.window.decorView
            androidx.core.view.WindowCompat.getInsetsController(ui.activity.window, view)
                .hide(androidx.core.view.WindowInsetsCompat.Type.ime())
        }
        ui.waitUntil(15000) {
            val view = ui.activity.window.decorView
            androidx.core.view.ViewCompat.getRootWindowInsets(view)
                ?.isVisible(androidx.core.view.WindowInsetsCompat.Type.ime()) == false
        }
        ui.onNodeWithText("更多").performScrollTo().assertIsDisplayed().performClick()
        ui.onNodeWithText("删除此轮").performClick()
        ui.onNodeWithText("确认删除").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.getJSONArray("turns").length() == 0 }
        ui.onNodeWithText("此对话暂无消息").assertExists()
        ui.runOnIdle {
            Assert.assertEquals(pinned.getString("chat"), client.chat)
            Assert.assertEquals(expected, client.state.getJSONObject("draft").getString("text"))
            Assert.assertEquals(expected, client.draft)
        }
        ui.onNodeWithText("对话设置").performClick()
        ui.onNodeWithText("只导出当前对话").performScrollTo().performClick()
        ui.onNodeWithText("包含已恢复的附件原件").performClick()
        ui.onNodeWithText("明文导出").assertIsNotEnabled()
        ui.onNodeWithText("取消").performClick()

        // Record an existing question and answer without launching an external app.
        ui.runOnIdle { client.panel = "accounts" }
        ui.onNodeWithText("官网模式 · 无需 API Key").performScrollTo().performClick()
        ui.onNodeWithText("创建本地记录").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.current?.optBoolean("web") == true }
        ui.onNodeWithText("打开 Grok 官网").assertExists()
        ui.onNodeWithText("记回复").assertIsNotEnabled()
        ui.onNodeWithText("输入或粘贴提问").performTextInput("offline question")
        ui.onNodeWithText("复制提问并打开官网").assertExists()
        ui.onNodeWithText("记回复").performClick()
        ui.onNodeWithText("保存问答").assertIsNotEnabled()
        ui.onNodeWithText("粘贴或输入回复").performScrollTo().performTextInput("offline answer")
        ui.onNodeWithText("返回").performScrollTo().performClick()
        val webOwner = ui.runOnIdle { client.owner }
        ui.runOnIdle { client.execute(command("activate", view.getString("owner"))) }
        ui.waitUntil(15000) { client.busy.isEmpty() && client.owner != webOwner }
        ui.runOnIdle {
            Assert.assertEquals("", client.manualAnswer)
            client.execute(command("activate", webOwner))
        }
        ui.waitUntil(15000) { client.busy.isEmpty() && client.owner == webOwner }
        ui.onNodeWithText("续写回复").performClick()
        ui.onNodeWithText("offline answer").assertExists()
        ui.onNodeWithText("保存问答").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel.isEmpty() && client.chat.isNotEmpty() }
        ui.runOnIdle {
            val turn = client.state.getJSONArray("turns").getJSONObject(0)
            Assert.assertEquals("offline question", turn.getString("q"))
            Assert.assertEquals("offline answer", turn.getString("a"))
            Assert.assertEquals("", client.draft)
            Assert.assertEquals("", client.manualAnswer)
            Assert.assertFalse(client.current!!.getBoolean("ready"))
        }
        ui.onNodeWithText("发送").assertDoesNotExist()
        ui.onNodeWithText("重新生成").assertDoesNotExist()

        val url = "https://grok.com/c/00000000-0000-4000-a000-000000000000"
        ui.onNodeWithText("对话设置").performClick()
        ui.onNodeWithText("官网对话链接").performScrollTo().performTextInput(url)
        ui.onNodeWithText("保存快捷入口").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.optString("webLink") == url }
        ui.onNodeWithText("继续官网对话").assertExists()
        ui.onNodeWithText("复制官网链接").performClick()
        val clipboard = checkNotNull(ui.activity.getSystemService(android.content.ClipboardManager::class.java))
        ui.runOnIdle { Assert.assertEquals(url, clipboard.primaryClip?.getItemAt(0)?.text?.toString()) }
        fun share(text: String) {
            ui.runOnIdle {
                ui.activity.startActivity(android.content.Intent(ui.activity, MainActivity::class.java)
                    .setAction(android.content.Intent.ACTION_SEND).setType("text/plain")
                    .putExtra(android.content.Intent.EXTRA_TEXT, text))
            }
            ui.waitUntil(15000) { client.incoming == text }
            ui.onNodeWithText("查看分享").performClick()
        }
        share("shared question")
        ui.runOnIdle { Assert.assertEquals("", client.draft) }
        ui.onNodeWithText("追加到提问草稿").performScrollTo().performClick()
        share("shared answer")
        ui.onNodeWithText("追加到待保存的回复").performScrollTo().performClick()
        ui.runOnIdle {
            Assert.assertEquals("shared question", client.draft)
            Assert.assertEquals("shared answer", client.manualAnswer)
            Assert.assertEquals(1, client.state.getJSONArray("turns").length())
        }
        ui.onNodeWithText("保存问答").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.state.getJSONArray("turns").length() == 2 }
        ui.runOnIdle { client.panel = "accounts" }
        ui.onNodeWithText("本机模型 · llama.cpp").performScrollTo().performClick()
        ui.onNodeWithText("保存本机模型").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.current?.optBoolean("local") == true }
        ui.onNodeWithText("local  ·  本机 ▾").assertExists()
        ui.onNodeWithText("联网与工具").assertDoesNotExist()
        ui.onNodeWithText("发送").assertIsNotEnabled()
        ui.runOnIdle { client.panel = "accounts" }
        ui.onNodeWithText("Continue with ChatGPT").performScrollTo().performClick()
        ui.onNodeWithText("代理地址（可选）").assertExists()
        ui.onNodeWithText("管理套餐用量 ↗").assertExists()
        // Exercise the JNI loopback listener without opening a browser or contacting a provider.
        ui.onNodeWithText("复制授权链接").performScrollTo().performClick()
        ui.waitUntil(15000) { client.loginCopies == 1 }
        val copied = ui.runOnIdle {
            val clip = checkNotNull(clipboard.primaryClip)
            Assert.assertTrue(clip.description.extras?.getBoolean("android.content.extra.IS_SENSITIVE") == true)
            clip.getItemAt(0).text.toString()
        }
        val authUri = android.net.Uri.parse(copied)
        Assert.assertTrue(copied.startsWith("https://auth.openai.com/api/accounts/authorize?"))
        Assert.assertTrue(authUri.getQueryParameter("redirect_uri")?.startsWith("http://127.0.0.1:") == true)
        Assert.assertTrue(authUri.getQueryParameter("code_challenge_method") == "S256")
        Assert.assertFalse(authUri.queryParameterNames.any { it in listOf("code_verifier", "access_token", "refresh_token", "code") })
        // Both actions must be visible immediately, away from the lower clipboard overlay.
        val screen = ui.activity.resources.displayMetrics
        for (label in listOf("重新复制链接", "取消登录")) {
            val node = ui.onNodeWithText(label).assertIsDisplayed().assertIsEnabled().fetchSemanticsNode()
            if (screen.heightPixels > screen.widthPixels) {
                Assert.assertTrue(label, node.boundsInWindow.bottom < screen.heightPixels * .70f)
            }
        }
        ui.runOnIdle { clipboard.clearPrimaryClip() }
        ui.onNodeWithText("重新复制链接").performClick()
        ui.onNodeWithText("已重新复制同一链接（第 2 次）。").assertIsDisplayed()
        ui.runOnIdle {
            Assert.assertTrue(copied == clipboard.primaryClip?.getItemAt(0)?.text?.toString())
            clipboard.clearPrimaryClip()
        }
        ui.onNodeWithText("取消登录").assertIsDisplayed().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.error == "已取消登录" }
        ui.runOnIdle { Assert.assertFalse(client.canCopyLoginLink || client.loginCopies != 0) }
        ui.onNodeWithText("知道了").performClick()
        ui.onNodeWithText("取消").performScrollTo().performClick()
        ui.runOnIdle { Assert.assertTrue(client.current!!.getBoolean("local")) }

        val fixture = """IMPORT
{"format":"my-grok-native","version":1,"accounts":[{"chatgpt":true,"name":"Sync","model":"example","proxy":"","chats":[]}]}"""
        val importedGPT = JSONObject(b.invoke(path, fixture.encodeToByteArray())!!.decodeToString())
        val syncOwner = importedGPT.getString("owner")
        val historyFile = ui.activity.cacheDir.resolve("history-test.json")
        historyFile.writeText("""[{"id":"example","title":"Imported","current_node":"a","mapping":{"q":{"parent":null,"message":{"author":{"role":"user"},"content":{"content_type":"text","parts":["question"]}}},"a":{"parent":"q","message":{"author":{"role":"assistant"},"content":{"content_type":"text","parts":["reply"]}}}}}]""")
        try {
            repeat(2) {
                java.io.FileInputStream(historyFile).use { input ->
                    android.os.ParcelFileDescriptor.dup(input.fd).use { parcel ->
                        val result = b.syncHistory(path, syncOwner.encodeToByteArray(), byteArrayOf(), parcel.fd)
                        Assert.assertEquals(1, JSONObject(result!!.decodeToString()).getJSONArray("chats").length())
                    }
                }
            }
        } finally { historyFile.delete() }
        ui.runOnIdle { client.view(syncOwner) }
        ui.waitUntil(15000) { client.busy.isEmpty() && client.owner == syncOwner }
        ui.runOnIdle { client.panel = "history" }
        ui.onNodeWithText("同步 ChatGPT 历史").performScrollTo().performClick()
        ui.onNodeWithText("选择导出文件").assertIsEnabled()
        ui.onNodeWithText("取消").performClick()
        ui.runOnIdle { Assert.assertEquals("", client.exportScope) }

        // Look up a reply from another profile, jump to its original turn and persist the switch.
        ui.runOnIdle { client.panel = "history" }
        ui.onNodeWithText("全局搜索").performScrollTo().performClick()
        ui.onNodeWithText("标题、提问或回复").performTextInput("OFFLINE ANSWER")
        ui.onNodeWithText("搜索全部账号").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.messageIndex.has("query") }
        ui.onNodeWithText("回复 · offline answer").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.current?.optBoolean("web") == true }
        ui.runOnIdle {
            Assert.assertEquals("a", client.state.getJSONObject("target").getString("side"))
            client.panel = "accounts"
        }
        val listFile = ui.activity.cacheDir.resolve("list-test.csv")
        try {
            val contentsCsv = "name,type,group\n个人,web,日常"
            listFile.writeText(contentsCsv)
            Assert.assertEquals(contentsCsv, listFile.inputStream().use { readAccountList(it) })
            Assert.assertTrue(runCatching { readAccountList(ByteArray(512 * 1024 + 1).inputStream()) }.isFailure)
            Assert.assertTrue(runCatching { readAccountList(byteArrayOf(-1).inputStream()) }.isFailure)
        } finally { listFile.delete() }
        ui.onNodeWithText("批量导入").performScrollTo().performClick()
        ui.onNodeWithText("选择 CSV 或 JSON 文件").assertIsEnabled()
        ui.onNodeWithText("账号清单").performTextInput("name,type,group\nExtra,api,Mobile\nTesting,api,Mobile")
        ui.onNodeWithText("预览清单").performScrollTo().performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("确认新增").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("新增 1 个 · 跳过重名 1 个").assertExists()
        ui.onNodeWithText("确认新增").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "accounts" }
        ui.onNodeWithText("知道了").performClick()
        ui.onNodeWithText("搜索账号、分组、备注、模型或连接方式").performScrollTo().performTextInput("Extra")
        ui.onNodeWithText("整理").performScrollTo().performClick()
        ui.onNodeWithText("备注").performScrollTo().performTextInput("Pinned")
        ui.onNode(isToggleable() and isOff()).performScrollTo().performClick()
        ui.onNodeWithText("保存整理").performScrollTo().performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "accounts" }
        ui.onNodeWithText("★ Extra").assertExists()
        ui.onNodeWithText("批量代理").performScrollTo().performClick()
        ui.onNodeWithText("筛选账号或分组").performScrollTo().performTextInput("Mobile")
        ui.onNodeWithText("选中筛选结果").performScrollTo().performClick()
        ui.onNodeWithText("代理地址（留空直连）").performScrollTo().performTextInput("http://localhost:8000")
        ui.onNodeWithText("核对更改").performScrollTo().performClick()
        ui.waitUntil(15000) { ui.onAllNodesWithText("修改 1 个账号的代理？").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("Extra · 直连 → http://localhost:8000").assertExists()
        ui.onNodeWithText("确认修改").performClick()
        ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "accounts" }
        ui.runOnIdle {
            val extra = client.accounts.single { it.getString("name") == "Extra" }
            Assert.assertEquals("http://localhost:8000", extra.getString("proxy"))
            Assert.assertEquals("Pinned", extra.getString("note"))
            Assert.assertTrue(client.current!!.getBoolean("web"))
        }
        checkAccountFilters(client)
        checkHistorySearch(client)
        checkLongModelList(client, view.getString("owner"))
        checkImportReview(client)
        checkHistoryActions(client)
    }

    private fun checkHistoryActions(client: Client) {
        val path = ui.activity.noBackupFilesDir.resolve("chat.db").path.encodeToByteArray()
        val fixture = """IMPORT
{"format":"my-grok-native","version":1,"accounts":[{"name":"History selection","model":"test","proxy":"","chats":[
{"title":"Batch pair A","model":"test","turns":[{"q":"first question","a":"first answer","marks":"a"}]},
{"title":"Batch pair B","model":"test","turns":[{"q":"second question","a":"second answer"}]},
{"title":"Excluded chat","model":"test","turns":[{"q":"excluded question","a":"excluded answer"}]}
]}]}"""
        val bridge = Bridge {}
        val view = JSONObject(bridge.invoke(path, fixture.encodeToByteArray())!!.decodeToString())
        val owner = view.getString("owner")
        val chat = view.getJSONArray("chats").rows().single { it.getString("title") == "Batch pair A" }.getString("id")
        ui.runOnIdle { client.view(owner, chat) }
        ui.waitUntil(15000) { client.busy.isEmpty() && client.chat == chat }
        ui.runOnIdle {
            client.draft = "unsent-history-draft"
            client.files = listOf(Pick("unsent.txt", byteArrayOf(1)))
            client.tools = setOf("web_search")
        }
        fun click(text: String) = ui.onNodeWithText(text).performScrollTo().assertIsEnabled().performClick()
        fun awaitPage(filter: String, count: Int, query: String = "", folder: String = "-") {
            ui.waitUntil(15000) {
                val state = client.state
                client.busy.isEmpty() && client.panel == "history" && state.optString("historyFilter") == filter &&
                    state.optString("search") == query && state.optString("folder") == folder &&
                    state.getJSONArray("chats").length() == count
            }
        }
        ui.onNodeWithText("历史").performClick()
        click("全部  ▾")
        click("未分类")
        awaitPage("", 3)
        click("含草稿")
        awaitPage("draft", 1)
        ui.runOnIdle { Assert.assertEquals(chat, client.state.getJSONArray("chats").getJSONObject(0).getString("id")) }
        click("含收藏")
        awaitPage("marked", 1)
        ui.runOnIdle {
            val row = client.state.getJSONArray("chats").getJSONObject(0)
            Assert.assertTrue(row.getBoolean("marked"))
            Assert.assertEquals(1, row.getInt("turnCount"))
        }
        val field = ui.onNodeWithText("搜索标题或正文")
        field.performScrollTo().performClick().performTextReplacement("Batch pair")
        ui.onNodeWithText("已置顶").assertIsNotEnabled()
        ui.onNodeWithText("批量整理").assertIsNotEnabled()
        field.performImeAction()
        awaitPage("marked", 1, "Batch pair")
        click("全部状态")
        awaitPage("", 2, "Batch pair")
        click("批量整理")
        ui.onNodeWithText("导出所选").assertIsNotEnabled()
        click("全选本页")
        click("置顶")
        ui.waitUntil(15000) {
            client.busy.isEmpty() && client.state.getJSONArray("chats").rows().count { it.optBoolean("pinned") } == 2
        }
        click("已置顶")
        awaitPage("pinned", 2, "Batch pair")
        click("批量整理")
        click("全选本页")
        ui.onNodeWithText("置顶").assertIsNotEnabled()
        click("取消置顶")
        awaitPage("pinned", 0, "Batch pair")
        ui.onNodeWithText("当前范围没有匹配的对话").assertExists()
        click("重置筛选")
        awaitPage("", 3, folder = "")

        val page = ui.runOnIdle { client.state }
        val ordered = page.getJSONArray("chats").rows().filter { it.getString("title").startsWith("Batch pair") }
        val selection = ordered.reversed().map { it.getString("id") }.toSet()
        click("批量整理")
        ordered.reversed().forEach { row ->
            ui.onNode(hasText(row.getString("title")) and isNotSelected() and hasClickAction())
                .performScrollTo().assertIsEnabled().performClick()
        }
        click("导出所选")
        ui.onNodeWithText("导出 2 条对话").assertExists()
        ui.onNodeWithText("Markdown 明文").assertIsEnabled()
        ui.onNodeWithText("JSON 备份").assertIsEnabled().performClick()
        ui.onNodeWithText("包含已恢复的附件原件").performScrollTo().performClick()
        ui.onNodeWithText("明文导出").assertIsNotEnabled()
        ui.onNodeWithText("取消").performClick()
        ui.onNodeWithText("已选 2 条").assertExists()
        click("导出所选")
        ui.onNodeWithText("取消").performClick()
        ui.runOnIdle {
            Assert.assertFalse(client.awaitingHistoryFile)
            client.startHistoryExport(page, emptySet(), HistoryFormat.JSON) { Assert.fail("Empty export") }
            Assert.assertFalse(client.awaitingHistoryFile)
            Assert.assertTrue(client.error.isNotEmpty())
            client.dismissFailure()
            client.startHistoryExport(page, selection, HistoryFormat.MARKDOWN) {}
            Assert.assertTrue(client.awaitingHistoryFile)
            client.startHistoryExport(page, selection, HistoryFormat.JSON) { Assert.fail("Second picker") }
            client.finishHistoryExport(null)
            Assert.assertFalse(client.awaitingHistoryFile)
            client.startHistoryExport(page, selection, HistoryFormat.JSON) { throw IllegalStateException("No document picker") }
            Assert.assertFalse(client.awaitingHistoryFile)
            Assert.assertTrue(client.error.isNotEmpty())
            client.dismissFailure()
        }
        // Supply a local destination in place of the system picker. Both writes use the real JNI and resolver.
        fun save(format: HistoryFormat): String {
            val file = ui.activity.cacheDir.resolve("history-batch-${format.name}")
            try {
                ui.runOnIdle {
                    client.panel = "history"
                    client.startHistoryExport(page, selection, format) {
                        Assert.assertEquals(format, it)
                        client.finishHistoryExport(android.net.Uri.fromFile(file))
                    }
                }
                ui.waitUntil(15000) { client.busy.isEmpty() && client.error.isNotEmpty() }
                ui.runOnIdle {
                    Assert.assertEquals("", client.panel)
                    Assert.assertFalse(client.awaitingHistoryFile)
                    Assert.assertEquals(chat, client.chat)
                    Assert.assertEquals("unsent-history-draft", client.draft)
                    Assert.assertEquals("unsent.txt", client.files.single().name)
                    Assert.assertEquals(setOf("web_search"), client.tools)
                    client.dismissFailure()
                }
                return file.readText().also {
                    Assert.assertFalse(it.contains("unsent-history-draft"))
                    Assert.assertFalse(it.contains("excluded question"))
                }
            } finally { file.delete() }
        }
        val accounts = JSONObject(save(HistoryFormat.JSON)).getJSONArray("accounts").rows()
        val chats = accounts.single().getJSONArray("chats").rows()
        Assert.assertEquals(ordered.map { it.getString("title") }, chats.map { it.getString("title") })
        val markdown = save(HistoryFormat.MARKDOWN)
        val offsets = ordered.map { markdown.indexOf(it.getString("title")) }
        Assert.assertTrue(offsets.first() >= 0 && offsets.last() > offsets.first())
    }

    private fun checkImportReview(client: Client) {
        val file = ui.activity.cacheDir.resolve("review-test.json")
        fun preview() {
            ui.runOnIdle { client.execute(command("import"), android.net.Uri.fromFile(file)) }
            ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "importPreview" }
        }
        try {
            val (owner, chat, count) = ui.runOnIdle { Triple(client.owner, client.chat, client.accounts.size) }
            val path = ui.activity.noBackupFilesDir.resolve("chat.db").path.encodeToByteArray()
            val config = command("export", owner).put("config", true)
            val bridge = Bridge {}
            val data = bridge.invoke(path, config.toString().encodeToByteArray())!!
            file.writeText(JSONObject(data.decodeToString()).getJSONObject("backup").toString())
            preview()
            ui.onNodeWithText("合并配置预览").assertExists()
            ui.onNodeWithText("确认合并").performScrollTo().performClick()
            ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "importReview" }
            ui.onNodeWithText("配置已合并").assertExists()
            ui.onNodeWithText("完成").performScrollTo().performClick()
            val newChatOwner = ui.runOnIdle {
                Assert.assertEquals(owner, client.owner)
                Assert.assertTrue(chat.isNotEmpty())
                Assert.assertEquals(chat, client.chat)
                Assert.assertEquals(count, client.accounts.size)
                client.accounts.single { it.getString("name") == "Extra" }.getString("id")
            }
            // Opening a new chat via view() leaves the last activated account in storage.
            ui.runOnIdle { client.view(newChatOwner) }
            ui.waitUntil(15000) { client.busy.isEmpty() && client.owner == newChatOwner && client.chat.isEmpty() }
            ui.runOnIdle {
                client.draft = "pending text"
                client.tools = setOf("web_search")
                client.files = listOf(Pick("pending.txt", "keep".encodeToByteArray()))
            }
            preview()
            ui.onNodeWithText("已选 1 个账号 · 配置无变化").assertExists()
            ui.onNodeWithText("未发送的附件", substring = true).assertDoesNotExist()
            ui.onNodeWithText("确认合并").performScrollTo().performClick()
            ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "importReview" }
            ui.onNodeWithText("完成").performScrollTo().performClick()
            ui.runOnIdle {
                Assert.assertEquals(newChatOwner, client.owner)
                Assert.assertEquals("", client.chat)
                Assert.assertEquals("pending text", client.draft)
                Assert.assertEquals("pending.txt", client.files.single().name)
                Assert.assertEquals(setOf("web_search"), client.tools)
            }
            val backup = """{"format":"my-grok-native","version":1,"accounts":[
                {"web":true,"name":"Review Web","model":"grok-web","proxy":"","chats":[]},
                {"name":"Review API","model":"grok-4.7","proxy":"","chats":[]},
                {"chatgpt":true,"name":"Review ChatGPT","model":"test","proxy":"","chats":[]},
                {"name":"Extra","model":"test","proxy":"","chats":[]}
            ]}"""
            file.writeText(backup)
            preview()
            ui.onNodeWithText("追加备份预览").assertExists()
            ui.onNodeWithText("已选 4 个账号 · 0 个对话").assertExists()
            ui.onNodeWithText("未发送的附件", substring = true).assertExists()
            ui.onNodeWithText("取消导入").performScrollTo().performClick()
            ui.runOnIdle {
                Assert.assertEquals(count, client.accounts.size)
                Assert.assertEquals("pending.txt", client.files.single().name)
                Assert.assertNull(client.importPreview)
            }
            preview()
            file.writeText(backup.replace("Review Web", "Changed Web"))
            ui.onNodeWithText("确认追加").performScrollTo().performClick()
            ui.waitUntil(15000) { client.busy.isEmpty() && client.error.isNotEmpty() }
            ui.onNodeWithText("文件或本机配置已变化", substring = true).assertExists()
            ui.onNodeWithText("知道了").performClick()
            ui.runOnIdle {
                Assert.assertEquals(count, client.accounts.size)
                Assert.assertNull(client.importPreview)
                Assert.assertEquals("pending.txt", client.files.single().name)
            }
            file.writeText(backup)
            preview()
            ui.onNodeWithText("清空").performScrollTo().performClick()
            ui.onNodeWithText("确认追加").assertIsNotEnabled()
            val search = ui.onNodeWithText("搜索账号、模型或类型")
            search.performScrollTo().performTextReplacement("grok-4.7")
            ui.onNodeWithText("Review API").performScrollTo().performClick()
            ui.onNodeWithText("已选 1 个账号 · 0 个对话").assertExists()
            ui.onNodeWithText("仅新增").performScrollTo().performClick()
            ui.onNodeWithText("已选 3 个账号 · 0 个对话").assertExists()
            ui.onNodeWithText("其中 2 个已选账号未显示", substring = true).assertExists()
            ui.onNodeWithText("确认追加").performScrollTo().performClick()
            ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "importReview" }
            ui.runOnIdle {
                Assert.assertEquals(count + 3, client.accounts.size)
                Assert.assertTrue(client.files.isEmpty())
                Assert.assertNull(client.importPreview)
            }
            ui.onNodeWithText("备份已追加").assertExists()
            ui.onNodeWithText("本次导入 3 个账号").assertExists()
            ui.onNodeWithText("可使用 1 · 待设置 2").assertExists()
            ui.onNodeWithText("Review ChatGPT").performScrollTo().performClick()
            ui.onNodeWithText("Continue with ChatGPT").assertExists()
            ui.onNodeWithText("取消").performScrollTo().performClick()
            ui.onNodeWithText("稍后设置").performScrollTo().performClick()
            ui.onNodeWithText("查看上次导入").performScrollTo().performClick()
            ui.onNodeWithText("Review API").performScrollTo().performClick()
            ui.onNodeWithText("保存账号").assertIsNotEnabled()
            ui.onNodeWithText("API Key").performScrollTo().performTextInput("test-fixture")
            ui.onNodeWithText("保存账号").performScrollTo().performClick()
            ui.waitUntil(15000) { client.busy.isEmpty() && client.panel == "importReview" }
            ui.onNodeWithText("可使用 2 · 待设置 1").assertExists()
            ui.onNodeWithText("Review API").assertDoesNotExist()
            ui.onNodeWithText("完成").performScrollTo().performClick()
            ui.runOnIdle {
                Assert.assertEquals("", client.panel)
                Assert.assertEquals("", client.error)
                Assert.assertEquals("Review Web", client.current!!.getString("name"))
                Assert.assertNull(client.importReview)
            }
        } finally { file.delete() }
    }

    private fun checkAccountFilters(client: Client) {
        val current = ui.runOnIdle { client.current!!.getString("name") }
        val field = ui.onNodeWithText("搜索账号、分组、备注、模型或连接方式")
        ui.onNodeWithText("Mobile").performScrollTo().performClick()
        field.performScrollTo().performClick().performTextReplacement("  eXtra   PINNED  ")
        field.performImeAction()
        ui.onNodeWithText("全部 1").assertExists()
        ui.onNodeWithText("待设置 1").performScrollTo().performClick()
        ui.onNodeWithText("★ Extra").assertExists()
        ui.onNodeWithText("可使用 0").performScrollTo().performClick()
        ui.onNodeWithText("没有匹配的账号").assertExists()
        ui.onNodeWithText("清空筛选").performScrollTo().performClick()
        // Reset clears the group, query and status together. A web record is usable without an API model.
        ui.onNodeWithText("★ Extra").assertExists()
        field.performScrollTo().performClick().performTextReplacement("官网 手动记录")
        field.performImeAction()
        ui.onNodeWithText("可使用 1").performScrollTo().performClick()
        ui.onNodeWithText("当前 · $current").performScrollTo().performClick()
        ui.runOnIdle { Assert.assertEquals("", client.panel) }
    }

    private fun checkHistorySearch(client: Client) {
        fun awaitResults(query: String, folder: String, count: Int) {
            ui.waitUntil(15000) {
                client.busy.isEmpty() && client.panel == "history" && client.state.optString("search") == query &&
                    client.state.optString("folder") == folder && client.state.getJSONArray("chats").length() == count
            }
        }
        ui.onNodeWithText("历史").performClick()
        ui.onNodeWithText("全部  ▾").performScrollTo().performClick()
        ui.onNodeWithText("未分类").performScrollTo().performClick()
        awaitResults("", "-", 1)
        val field = ui.onNodeWithText("搜索标题或正文")
        field.performScrollTo().performTextReplacement("界".repeat(86))
        ui.onNodeWithText("最多 256 个 UTF-8 字节").assertExists()
        ui.onNodeWithText("搜索").assertIsNotEnabled()
        ui.onNodeWithText("清除").performScrollTo().performClick()
        ui.onNodeWithText("批量整理").assertIsEnabled()
        field.performScrollTo().performClick().performTextReplacement("  OFFLINE ANSWER  ")
        ui.onNodeWithText("批量整理").assertIsNotEnabled()
        field.performImeAction()
        awaitResults("OFFLINE ANSWER", "-", 1)
        ui.onNodeWithText("清除").performScrollTo().performClick()
        awaitResults("", "-", 1)
        field.performScrollTo().performTextReplacement("no-such-history-row")
        ui.onNodeWithText("搜索").performScrollTo().performClick()
        awaitResults("no-such-history-row", "-", 0)
        ui.onNodeWithText("当前范围没有匹配的对话").assertExists()
        ui.onNodeWithText("重置筛选").performScrollTo().performClick()
        awaitResults("", "", 1)
        ui.onNodeWithText("重置筛选").assertDoesNotExist()
        ui.onNodeWithText("批量整理").performScrollTo().assertIsEnabled().performClick()
        ui.onNodeWithText("全选本页").performScrollTo().performClick()
        ui.onNodeWithText("已选 1 条").assertExists()
        ui.onNodeWithText("清空选择").performScrollTo().performClick()
        ui.onNodeWithText("移动到…").assertIsNotEnabled()
        ui.onNodeWithText("取消选择").performScrollTo().performClick()
        ui.runOnIdle { client.panel = "" }
    }

    private fun checkLongModelList(client: Client, apiOwner: String) {
        val previous = ui.runOnIdle { client.owner to client.chat }
        ui.runOnIdle { client.view(apiOwner) }
        ui.waitUntil(15000) { client.busy.isEmpty() && client.owner == apiOwner }
        ui.runOnIdle {
            // Exercise the same catalog state as a refresh without issuing a network request.
            client.models = (1..27).map { "qa-catalog-$it" } + listOf("  qa-catalog-27  ", "")
            client.modelNames = JSONObject().put("qa-catalog-27", "Demo Vision")
            client.panel = "models"
        }
        val field = ui.onNodeWithText("搜索或输入模型 ID")
        field.performScrollTo().performClick().performTextReplacement("qa-catalog-")
        field.performImeAction()
        ui.onNodeWithText("显示 24 / 27 个模型").assertExists()
        ui.onNodeWithText("Demo Vision").assertDoesNotExist()
        ui.onNodeWithText("显示更多模型（还剩 3）").performScrollTo().performClick()
        ui.onNodeWithText("显示 27 / 27 个模型").assertExists()
        ui.onNodeWithText("Demo Vision").performScrollTo().assertIsDisplayed()
        field.performScrollTo().performClick().performTextReplacement("VISION qa-catalog")
        field.performImeAction()
        ui.onNodeWithText("显示 1 / 1 个模型").assertExists()
        ui.onNodeWithText("qa-catalog-27").assertExists()
        ui.onNodeWithText("使用输入的 ID").assertIsNotEnabled()
        ui.onNodeWithText("只看收藏").performScrollTo().performClick()
        ui.onNodeWithText("没有匹配的收藏模型").assertExists()
        ui.onNodeWithText("清空筛选").performScrollTo().performClick()
        field.performScrollTo().performClick().performTextReplacement("qa-catalog-")
        field.performImeAction()
        ui.onNodeWithText("显示 24 / 27 个模型").assertExists()
        ui.runOnIdle { client.view(previous.first, previous.second) }
        ui.waitUntil(15000) {
            client.busy.isEmpty() && client.owner == previous.first && client.chat == previous.second &&
                client.panel.isEmpty()
        }
        ui.runOnIdle { Assert.assertEquals("", client.error) }
    }
}
