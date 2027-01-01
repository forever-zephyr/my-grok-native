@file:OptIn(androidx.compose.material3.ExperimentalMaterial3ExpressiveApi::class,
    androidx.compose.material3.ExperimentalMaterial3Api::class)

package dev.mygrok.nativeapp

import android.app.Application
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.SystemClock
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.*
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.*
import androidx.compose.foundation.interaction.collectIsDraggedAsState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import androidx.activity.viewModels
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.TextFieldValue
import kotlinx.coroutines.*
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream

internal fun JSONArray.rows() = List(length()) { getJSONObject(it) }
internal fun command(op: String, owner: String = "", chat: String = "") =
    JSONObject().put("op", op).put("owner", owner).put("chat", chat)

// Order lifecycle flushes before the next screen's initial read, even after recreation.
private val storage = Dispatchers.IO.limitedParallelism(1)
private val draftScope = CoroutineScope(SupervisorJob() + storage)

class Client(app: Application) : AndroidViewModel(app) {
    private val resolver = app.contentResolver
    private val path = app.noBackupFilesDir.resolve("chat.db").path.encodeToByteArray()
    var state by mutableStateOf(JSONObject())
        private set
    var busy by mutableStateOf("")
    var error by mutableStateOf("")
    var retry by mutableStateOf<JSONObject?>(null)
        private set

    var planLimited by mutableStateOf(false)
        private set

    fun dismissFailure() {
        planLimited = false
        retry = null
        error = ""
    }

    internal fun handleFailure(task: JSONObject, result: JSONObject) {
        if (result.optBoolean("signedOut") && task.optString("owner") == owner) {
            current?.put("ready", false)?.put("signedIn", false)
            state = JSONObject(state, state.keys().asSequence().toList().toTypedArray())
            models = emptyList()
            modelNames = JSONObject()
            if (panel == "models") panel = ""
        }
        planLimited = result.optBoolean("managePlan")
        error = result.getString("error")
        val op = task.getString("op")
        retry = if (result.optBoolean("retryable") && (op == "send" || op == "models")) task else null
    }

    fun retryRequest() {
        val task = retry ?: return
        dismissFailure()
        if (task.getString("op") == "models") execute(task)
        else if (task.optString("owner") == owner && task.optString("chat") == chat &&
            task.optString("fork") == fork && task.getString("text") == draft) send()
        else error = "草稿或对话已经变化，请核对后手动发送。"
    }
    var input by mutableStateOf(TextFieldValue())
        private set
    var draft: String
        get() = input.text
        set(value) { changeInput(TextFieldValue(value, TextRange(value.length)), force = true) }
    private var dirty = false
    private var debounce: Job? = null
    private var pendingSave: Deferred<Boolean>? = null

    fun changeInput(value: TextFieldValue, force: Boolean = false) {
        if (busy.isNotEmpty() || owner.isEmpty()) return
        if (value.text.length > 65536 || '\u0000' in value.text) {
            error = "输入过长或包含无效字符"
            return
        }
        val changed = force || value.text != input.text
        input = value
        if (changed) scheduleDraft()
    }

    fun changeReply(value: String) {
        if (busy.isNotEmpty() || current?.optBoolean("web") != true || value == manualAnswer) return
        if ('\u0000' in value || value.length > 1048576 ||
            (value.length > 1048576 / 3 && value.encodeToByteArray().size > 1048576)) {
            error = "回复含无效字符或超过 1 MiB，请分段记录。"
            return
        }
        manualAnswer = value
        scheduleDraft()
    }

    private fun scheduleDraft() {
        dirty = true
        debounce?.cancel()
        debounce = viewModelScope.launch {
            delay(500)
            debounce = null
            flushDraft()
        }
    }

    fun flushDraft(): Deferred<Boolean>? {
        debounce?.cancel()
        debounce = null
        if (!dirty) return pendingSave
        val task = command("draft", owner, chat).put("text", draft).put("fork", fork).put("previous", previousDraft)
        if (current?.optBoolean("web") == true) task.put("reply", manualAnswer)
        dirty = false
        val save = draftScope.async {
            try {
                val bytes = checkNotNull(bridge.invoke(path, task.toString().encodeToByteArray()))
                JSONObject(bytes.decodeToString()).optBoolean("saved")
            } catch (_: Exception) { false }
        }
        pendingSave = save
        viewModelScope.launch {
            val saved = save.await()
            if (pendingSave === save) {
                pendingSave = null
                if (!saved) {
                    dirty = true
                    error = "草稿保存失败，输入已保留。请检查存储空间。"
                }
            }
        }
        return save
    }

    private fun restoreDraft(result: JSONObject) {
        val saved = result.getJSONObject("draft")
        val text = saved.optString("text")
        fork = saved.optString("fork")
        previousDraft = saved.optString("previous")
        manualAnswer = saved.optString("reply")
        input = TextFieldValue(text, TextRange(text.length))
        dirty = false
    }
    var quoteFocus by mutableStateOf(false)
    var partial by mutableStateOf("")
    var panel by mutableStateOf("")
    internal var importReview by mutableStateOf<ImportReview?>(null)
        private set
    internal var importPreview by mutableStateOf<JSONObject?>(null)
        private set
    // Keep the picker grant and backup password only for this pending confirmation.
    private class ImportSource(val uri: Uri, val password: String, val originals: Boolean, val back: String)
    private var importSource: ImportSource? = null
    private fun clearImportPreview() {
        importSource = null
        importPreview = null
    }
    internal fun cancelImportPreview() {
        panel = importSource?.back.orEmpty()
        clearImportPreview()
    }
    internal fun confirmImport(selection: List<Int>) {
        val source = importSource ?: return
        val report = importPreview ?: return
        if (busy.isNotEmpty() || panel != "importPreview" || selection.isEmpty()) return
        val task = command("applyImport").put("password", source.password).put("originals", source.originals)
            .put("receipt", report.getString("receipt")).put("selection", JSONArray(selection))
        if (report.getString("importKind") == "config" && owner.isNotEmpty()) {
            task.put("returnOwner", owner).put("returnChat", chat)
        }
        execute(task, source.uri)
    }
    private var editingImport = false
    internal fun setupImportedAccount(account: JSONObject) {
        if (account.optString("id") !in (importReview?.ids ?: return) || account.accountSetupReason() == null) return
        editingImport = true
        if (account.optBoolean("chatgpt")) editGPT(account) else edit(account)
    }
    internal fun closeAccountEditor() {
        panel = if (editingImport && importReview != null) "importReview" else ""
        editingImport = false
    }
    internal fun dismissPanel() {
        clearImportPreview()
        historyDestination = null
        editingImport = false
        panel = ""
    }
    internal fun finishImportReview() {
        importReview = null
        dismissPanel()
    }
    var editing by mutableStateOf<JSONObject?>(null)
    var manualAnswer by mutableStateOf("")
        private set
    var incoming by mutableStateOf("")
    fun editGPT(p: JSONObject? = null) {
        editing = p
        panel = "chatgpt"
    }
    fun managePlan() {
        runCatching { browse("https://chatgpt.com/settings/usage") }.onFailure { error = "无法打开浏览器" }
    }
    private var loginLink by mutableStateOf("")
    val canCopyLoginLink get() = loginLink.isNotEmpty() && busy == "loginGPT"
    var loginCopies by mutableIntStateOf(0)
        private set
    @Volatile private var loginCancelled = false

    fun copyLoginLink() {
        if (canCopyLoginLink && copyText(getApplication<Application>(), loginLink, "授权链接", sensitive = true)) {
            loginCopies++
        }
    }

    private fun browse(url: String) {
        getApplication<Application>().startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url))
            .addCategory(Intent.CATEGORY_BROWSABLE).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    }
    fun editLocal(p: JSONObject? = null) {
        editing = p
        panel = "localEdit"
    }
    fun editWeb(p: JSONObject? = null) {
        editing = p
        panel = "webEdit"
    }
    val reader = Reader(app) { error = it }
    var files by mutableStateOf(listOf<Pick>())
    var tools by mutableStateOf(setOf<String>())
    internal var preview by mutableStateOf<PictureRequest?>(null)
    internal suspend fun recoveredPicture(task: JSONObject): ByteArray = withContext(storage) {
        val bytes = checkNotNull(bridge.invoke(path, ("FILE\n" + task).encodeToByteArray()))
        require(bytes.firstOrNull() == 0.toByte())
        bytes
    }
    internal fun previewSample(width: Int, height: Int) = bridge.previewSample(width, height)
    var confirmUpload by mutableStateOf(false)
    private var pickerFor: Pair<String,String>? = null
    fun markPicker() { pickerFor = owner to chat }
    fun acceptPicker(): Boolean {
        val ok = pickerFor == (owner to chat) && busy.isEmpty()
        pickerFor = null
        return ok
    }
    fun attach(uris: List<Uri>) {
        if (busy.isNotEmpty()) return
        busy="reading"
        val currentFiles=files
        viewModelScope.launch {
            try { files=withContext(Dispatchers.IO){readPicks(resolver,uris,currentFiles)} }
            catch(e: CancellationException) { throw e }
            catch(_: Exception) { error="附件读取失败。请选择最多 4 个非空文件，合计不超过 8 MiB。" }
            finally {busy=""}
        }
    }
    var modelNames by mutableStateOf(JSONObject())
    var models by mutableStateOf(listOf<String>())
    val owner get() = state.optString("owner")
    val chat get() = state.optString("chat")
    val accounts get() = state.optJSONArray("accounts")?.rows().orEmpty()
    val current get() = accounts.find { it.getString("id") == owner }
    var fork by mutableStateOf("")
    private var previousDraft = ""
    var exportScope by mutableStateOf("")
    var pendingFile: JSONObject? = null
    fun branch(turn: JSONObject, regenerate: Boolean) {
        if (fork.isEmpty()) previousDraft = draft
        fork = turn.getString("id")
        draft = turn.getString("q")
        if (turn.optJSONObject("info")?.has("files")==true ||
            turn.optJSONObject("versions")?.optJSONObject("q")?.has("files")==true) {
            error="附件不会自动重发。请重新选择需要的文件后发送。"
        } else if (regenerate && files.isEmpty() && tools.isEmpty()) send()
    }
    fun cancelFork() {
        fork = ""
        draft = previousDraft
        previousDraft = ""
    }
    fun send() {
        if(files.isNotEmpty()) confirmUpload=true else submit()
    }
    fun submit() {
        confirmUpload=false
        reader.stop()
        execute(command("send",owner,chat).put("text",draft).put("fork",fork)
            .put("tools",JSONArray(tools.toList())).put("files",JSONArray(files.map { it.name })))
    }
    var usage by mutableStateOf(JSONObject())
        private set
    fun loadUsage(days: Int = 7, daily: Boolean = false, page: Int = 0, clear: Boolean = false) =
        execute(command(if (clear) "clearUsage" else "usage", owner)
            .put("days", days).put("daily", daily).put("page", page).put("confirmed", clear))
    var messageIndex by mutableStateOf(JSONObject())
        private set
    fun loadIndex(saved: Boolean, page: Int = 0) =
        execute(command("index", owner, chat).put("saved", saved).put("page", page))
    fun history(query: String, page: Int = 0, historyFilter: String = state.optString("historyFilter")) =
        execute(command("view", owner, chat).put("history", true).put("search", query).put("page", page)
            .put("historyFilter", historyFilter).put("before", state.optString("before")))
    fun openHistory() {
        // A draft edit or a newly marked message can move the current chat into or out of a filtered page.
        if (state.optString("historyFilter") in listOf("draft", "marked")) {
            history(state.optString("search"), state.optInt("page"))
        } else panel = "history"
    }
    fun readPage(before: String) = execute(command("view",owner,chat).put("before",before))
    fun exportCommand() = when (exportScope) {
        "config" -> command("export").put("config", true)
        "account" -> command("export",owner)
        "chat" -> command("export",owner,chat)
        else -> command("export")
    }

    // Keep batch exports separate from the unscoped export fallback and from the import picker.
    private class HistoryDestination(val source: JSONObject, val task: JSONObject)
    private var historyDestination by mutableStateOf<HistoryDestination?>(null)
    internal val awaitingHistoryFile get() = historyDestination != null

    internal fun startHistoryExport(
        source: JSONObject,
        selected: Set<String>,
        format: HistoryFormat,
        password: String = "",
        originals: Boolean = false,
        launch: (HistoryFormat) -> Unit,
    ) {
        if (busy.isNotEmpty() || awaitingHistoryFile || pendingFile != null || panel != "history") return
        val ordered = source.optJSONArray("chats")?.rows().orEmpty()
            .map { it.optString("id") }.filter { it in selected }
        if (state !== source || owner.isBlank() || ordered.size !in 1..50 ||
            ordered.size != selected.size || ordered.toSet() != selected || ordered.any(String::isBlank)) {
            error = "请选择当前页的 1 至 50 条对话。"
            return
        }
        val task = command(format.op, owner).put("ids", JSONArray(ordered))
        if (format == HistoryFormat.JSON) task.put("password", password).put("originals", originals)
        historyDestination = HistoryDestination(source, task)
        try {
            launch(format)
        } catch (_: Exception) {
            historyDestination = null
            error = "无法打开保存位置选择器"
        }
    }

    internal fun finishHistoryExport(uri: Uri?) {
        val destination = historyDestination
        historyDestination = null
        if (uri == null) return
        if (destination == null || destination.source !== state || busy.isNotEmpty() || panel != "history") {
            error = "当前账号或历史列表已变化，请重新选择对话。"
            return
        }
        execute(destination.task, uri)
    }
    private val stream = StringBuilder()
    private var last = 0L
    private var generation = 0
    private val bridge = Bridge { text ->
        stream.append(text)
        val now = SystemClock.elapsedRealtime()
        if (now - last > 60) {
            last = now
            val snapshot = stream.toString()
            val id = generation
            viewModelScope.launch { if (generation == id && busy == "send") partial = snapshot }
        }
    }

    init { execute(command("view")) }
    override fun onCleared() {
        clearImportPreview()
        historyDestination = null
        pendingFile = null
        flushDraft()
        reader.stop()
        if (busy in listOf("send", "models", "probe", "loginGPT", "syncHistory", "dav", "globalSearch", "import", "applyImport")) cancel()
    }
    fun cancel() {
        if (busy == "loginGPT") {
            loginCancelled = true
            loginLink = ""
            loginCopies = 0
        }
        bridge.cancel()
    }
    fun edit(p: JSONObject?) {
        editing = p
        panel = "edit"
    }
    fun view(id: String = owner, thread: String = "", page: Int = 0) =
        execute(command("view", id, thread).put("page", page))

    fun execute(cmd: JSONObject, uri: Uri? = null, copyLogin: Boolean = false, onPreview: ((JSONObject) -> Unit)? = null) {
        if (busy.isNotEmpty()) return
        val op = cmd.getString("op")
        val writing = op == "export" || op == "transcript" || op == "attachment"
        if (op == "version" || op == "deleteTurn" || op == "find") reader.stop()
        val payload = if(op=="send") files.map { it.data }.toTypedArray() else emptyArray()
        val saved = flushDraft()
        busy = op
        dismissFailure()
        stream.setLength(0)
        generation++
        if (op == "loginGPT") {
            loginCancelled = false
            val request = generation
            // JNI supplies the complete authorization URL only after binding the callback socket.
            bridge.openBrowser = { url ->
                // JNI resets its cancellation flag at dispatch, after any queued draft save.
                if (loginCancelled) bridge.cancel()
                else viewModelScope.launch {
                    if (request == generation && busy == "loginGPT" && !loginCancelled) {
                        loginLink = url
                        if (copyLogin) copyLoginLink()
                        else runCatching { browse(url) }.onFailure {
                            error = "无法打开默认浏览器，请复制授权链接到本机浏览器。"
                        }
                    }
                }
            }
        }
        viewModelScope.launch {
            try {
                if (saved?.await() == false) {
                    error = "草稿保存失败，输入已保留。请检查存储空间。"
                    return@launch
                }
                if (op == "loginGPT" && loginCancelled) return@launch
                val result = withContext(storage) {
                    if (op == "previewAccounts" && uri != null) {
                        val text = checkNotNull(resolver.openInputStream(uri)).use { readAccountList(it) }
                        cmd.put("text", text)
                    }
                    if (op == "syncHistory") {
                        return@withContext checkNotNull(resolver.openFileDescriptor(checkNotNull(uri), "r")).use { file ->
                            val response = bridge.syncHistory(path, cmd.getString("owner").encodeToByteArray(),
                                cmd.getString("chat").encodeToByteArray(), file.fd)
                            JSONObject(checkNotNull(response).decodeToString())
                        }
                    }
                    val importing = op == "import" || op == "applyImport"
                    val bytes = if (importing) {
                        val buffer = ByteArrayOutputStream()
                        val options = JSONObject().put("password", cmd.optString("password"))
                            .put("originals", cmd.optBoolean("originals"))
                        if (op == "applyImport") {
                            options.put("receipt", cmd.getString("receipt")).put("selection", cmd.getJSONArray("selection"))
                            if (cmd.has("returnOwner")) options.put("returnOwner", cmd.getString("returnOwner"))
                                .put("returnChat", cmd.getString("returnChat"))
                        }
                        val header = (if (op == "import") "REVIEW\n" else "APPLY!\n") + options.toString() + "\n"
                        buffer.write(header.encodeToByteArray())
                        checkNotNull(resolver.openInputStream(checkNotNull(uri))).use { input ->
                            val block = ByteArray(16384)
                            var total = 0
                            while (true) {
                                val count = input.read(block)
                                if (count < 0) break
                                require(count > 0)
                                total += count
                                require(total <= 16 * 1024 * 1024)
                                buffer.write(block, 0, count)
                            }
                        }
                        buffer.toByteArray()
                    } else if (writing) ("FILE\n" + cmd.toString()).encodeToByteArray()
                    else cmd.toString().encodeToByteArray()
                    val response = try { checkNotNull(bridge.invoke(path, bytes, payload)) }
                        finally { if (importing) bytes.fill(0) }
                    if (writing && response.firstOrNull() == 0.toByte()) {
                        checkNotNull(resolver.openOutputStream(checkNotNull(uri), "wt")).use {
                            it.write(response, 1, response.size - 1)
                        }
                        JSONObject()
                    } else JSONObject(response.decodeToString())
                }
                when {
                    result.has("error") -> {
                        if (op == "applyImport") cancelImportPreview()
                        handleFailure(cmd, result)
                    }
                    op == "import" -> {
                        importSource = ImportSource(checkNotNull(uri), cmd.optString("password"),
                            cmd.optBoolean("originals"), panel)
                        importPreview = result
                        panel = "importPreview"
                    }
                    op == "usage" || op == "clearUsage" -> {
                        usage = result
                        panel = "usage"
                    }
                    op == "preferences" -> {
                        val prefs = result.getJSONObject("preferences")
                        val updated = JSONObject(state, state.keys().asSequence().toList().toTypedArray())
                            .put("preferences", prefs)
                        if (chat.isEmpty()) updated.put("starters", prefs.getJSONArray("starters"))
                        state = updated
                        panel = ""
                    }
                    op == "probe" || op == "previewAccounts" || op == "previewProxy" -> onPreview?.invoke(result)
                    op == "globalSearch" -> messageIndex = result
                    op == "models" -> {
                        val ids = result.getJSONArray("models")
                        modelNames = result.optJSONObject("names") ?: JSONObject()
                        models = List(ids.length()) { ids.getString(it) }
                    }
                    op == "index" -> {
                        messageIndex = result
                        panel = "index"
                    }
                    op == "mark" -> {
                        // Retain the chat cursor while keeping the corresponding history badge current.
                        val turns = state.getJSONArray("turns")
                        val index = turns.rows().indexOfFirst { it.getString("id") == result.getString("turn") }
                        if (index >= 0) {
                            val old = turns.getJSONObject(index)
                            turns.put(index, JSONObject(old, old.keys().asSequence().toList().toTypedArray())
                                .put("marks", result.getString("marks")))
                            state.getJSONArray("chats").rows().firstOrNull { it.getString("id") == chat }
                                ?.put("marked", result.getBoolean("marked"))
                            state = JSONObject(state, state.keys().asSequence().toList().toTypedArray())
                        }
                    }
                    op == "quote" -> {
                        restoreDraft(result)
                        quoteFocus = true
                    }
                    op == "attachment" -> error = "附件已另存。请确认来源可信后再打开。"
                    op == "transcript" -> { panel = ""; error = "已保存 Markdown 明文对话" }
                    op == "export" -> { panel = ""; error = "已导出，文件不含 API Key" }
                    else -> {
                        val accountChanged = owner != result.optString("owner") ||
                            (op == "logout" && cmd.optString("owner") == owner)
                        if (op == "batchProxy" || op == "dav" || op == "applyImport" || accountChanged || ((op == "loginGPT" || op == "save" || op == "saveLocal") && cmd.optString("owner") == owner)) {
                            modelNames = JSONObject()
                            models = emptyList()
                            usage = JSONObject()
                        }
                        if (op == "send" || op == "record" || accountChanged || chat != result.optString("chat")) {
                            reader.stop()
                            pickerFor = null
                            confirmUpload = false
                            preview = null
                            files=emptyList()
                            tools=emptySet()
                            restoreDraft(result)
                        }
                        messageIndex = JSONObject()
                        state = result
                        panel = when {
                            op == "applyImport" -> {
                                clearImportPreview()
                                importReview = ImportReview(result)
                                editingImport = false
                                "importReview"
                            }
                            editingImport && op in listOf("loginGPT", "save", "deleteAccount", "logout") -> {
                                editingImport = false
                                "importReview"
                            }
                            op == "dav" && cmd.optString("action") == "check" -> "dav"
                            op == "favorite" -> "models"
                            op in listOf("labels", "batchProxy", "addAccounts") -> "accounts"
                            op == "syncHistory" || op == "organize" || (op == "view" && cmd.optBoolean("history")) -> "history"
                            else -> ""
                        }
                        if(result.has("warning")) error=result.getString("warning")
                        if (op == "addAccounts" || op == "syncHistory" || op == "dav") error = result.getString("summary")
                    }
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                if (op == "applyImport") cancelImportPreview()
                error = if (op == "syncHistory") "无法读取历史，请先将导出文件下载到本机"
                    else if (op == "import" || op == "applyImport") "无法读取备份，请重新选择不超过 16 MiB 的本机文件。"
                    else if (op == "previewAccounts") "无法读取清单，请选择不超过 512 KiB 的 UTF-8 文件"
                    else "操作失败，请检查文件权限、格式和大小（最多 16 MiB）"
            } finally {
                if (op == "loginGPT") {
                    bridge.openBrowser = null
                    loginLink = ""
                    loginCopies = 0
                }
                partial = ""
                busy = ""
            }
        }
    }
}

class MainActivity : ComponentActivity() {
    private val client by viewModels<Client>()

    private fun receiveShare(source: Intent) {
        if (source.action != Intent.ACTION_SEND || source.type != "text/plain") return
        val text = runCatching { source.getCharSequenceExtra(Intent.EXTRA_TEXT)?.toString() }.getOrNull()
        // A warm share arrives via onNewIntent. Keep the original launch intent intact
        // so the activity retains its identity across pause, resume and recreation.
        source.replaceExtras(null as Bundle?)
        source.clipData = null
        if (text.isNullOrBlank() || text.length > 1048576 || text.encodeToByteArray().size > 1048576 || '\u0000' in text) {
            client.error = "请选择有效的纯文本，最多 1 MiB。"
        } else if (client.incoming.isNotEmpty()) {
            client.error = "请先处理上一条分享，再分享新内容。"
        } else client.incoming = text
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        receiveShare(intent)
    }

    override fun onStop() {
        client.flushDraft()
        super.onStop()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState == null) receiveShare(intent)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        setContent {
            val dark = darkReading(client.state.optJSONObject("preferences")?.optString("theme"))
            LaunchedEffect(dark) {
                val bars = androidx.core.view.WindowCompat.getInsetsController(window, window.decorView)
                bars.isAppearanceLightStatusBars = !dark
                bars.isAppearanceLightNavigationBars = !dark
            }
            MaterialExpressiveTheme(colorScheme = if (dark) darkColorScheme() else lightColorScheme()) {
                Home(client)
            }
        }
    }
}

@Composable private fun Home(vm: Client) {
    val focus = remember { FocusRequester() }
    val active = vm.current
    val web = active?.optBoolean("web") == true
    val gpt = active?.optBoolean("chatgpt") == true
    val local = active?.optBoolean("local") == true
    val idle = vm.busy.isEmpty() && !vm.awaitingHistoryFile
    fun handleFile(uri: Uri?) {
        val task = vm.pendingFile
        vm.pendingFile = null
        if (uri != null && task?.optString("op") == "syncHistory" &&
            (task.optString("owner") != vm.owner || task.optString("chat") != vm.chat)) {
            vm.error = "当前账号或对话已切换，请重新选择文件"
        } else if (uri != null && task != null) vm.execute(task, uri)
        else if (uri != null) vm.error = "操作已过期，请重新选择文件"
    }
    val export = rememberLauncherForActivityResult(CreateDocument("application/json"), ::handleFile)
    val attachment = rememberLauncherForActivityResult(CreateDocument("application/octet-stream"), ::handleFile)
    val transcript = rememberLauncherForActivityResult(CreateDocument("text/markdown"), ::handleFile)
    val restore = rememberLauncherForActivityResult(OpenDocument(), ::handleFile)
    // Register outside the sheet so rotation or dismissal never routes a result to another picker.
    val historyJson = rememberLauncherForActivityResult(CreateDocument("application/json"), vm::finishHistoryExport)
    val historyMarkdown = rememberLauncherForActivityResult(CreateDocument("text/markdown"), vm::finishHistoryExport)
    if (vm.busy == "import" || vm.busy == "applyImport") {
        AlertDialog(onDismissRequest = {}, title = {
            Text(if (vm.busy == "import") "正在检查备份和配置" else "正在导入所选账号")
        }, text = { LinearProgressIndicator(Modifier.fillMaxWidth()) }, confirmButton = {})
    }
    if (vm.busy == "syncHistory") {
        AlertDialog(onDismissRequest = {}, title = { Text("正在同步历史") },
            text = { LinearProgressIndicator(Modifier.fillMaxWidth()) },
            confirmButton = { TextButton(vm::cancel) { Text("取消同步") } })
    }
    if (vm.exportScope == "syncHistory") {
        AlertDialog(onDismissRequest = { vm.exportScope = "" }, title = { Text("同步到「${active?.optString("name")}」？") },
            text = { Text("在 ChatGPT 的设置 → 数据控制中导出数据，选择下载的 ZIP 或对话 JSON。请核对来源账号。\n\n只向本机追加当前分支的文字问答，不上传文件。重复内容会跳过，冲突另存。本地历史未加密，续聊时会发送所选上下文。") },
            confirmButton = { TextButton({
                vm.pendingFile = command("syncHistory", vm.owner, vm.chat)
                vm.exportScope = ""
                restore.launch(arrayOf("application/json", "application/zip", "application/x-zip-compressed", "application/octet-stream", "text/plain"))
            }, enabled = idle && gpt) { Text("选择导出文件") } },
            dismissButton = { TextButton({ vm.exportScope = "" }) { Text("取消") } })
    } else if (vm.exportScope.isNotEmpty()) {
        val importing = vm.exportScope == "import"
        BackupPassword(importing, vm.exportScope == "config", { vm.exportScope = "" }) { password, originals ->
            vm.pendingFile = (if (importing) command("import") else vm.exportCommand()).put("password",password)
                .put("originals",originals)
            val scope = vm.exportScope
            vm.exportScope = ""
            try {
                if (importing) restore.launch(arrayOf("application/json","application/zip","application/x-zip-compressed","application/octet-stream"))
                else export.launch("my-grok-$scope.json")
            } catch (_: Exception) {
                vm.pendingFile = null
                vm.error = "无法打开文件选择器，请检查系统文件应用。"
            }
        }
    }
    vm.preview?.let { key(it) { PictureDialog(vm, it) } }
    if(vm.confirmUpload) AlertDialog(onDismissRequest={vm.confirmUpload=false},
        title={Text("向 Grok 发送附件？")},
        text={Text(vm.files.joinToString("\n"){it.name}+"\n\n图片和文本只随本次请求发送。PDF 和 Office 文档将临时上传，设定 1 小时过期，结束时尝试删除。附件名会写入历史。")},
        confirmButton={TextButton(vm::submit){Text("确认发送")}},
        dismissButton={TextButton({vm.confirmUpload=false}){Text("取消")}})
    val turns = vm.state.optJSONArray("turns")?.rows().orEmpty()
    val list = rememberLazyListState()
    val sending = vm.busy == "send"
    val match = vm.state.optJSONObject("match")
    LaunchedEffect(vm.quoteFocus, idle) {
        if (vm.quoteFocus && idle) {
            focus.requestFocus()
            vm.quoteFocus = false
        }
    }
    val target = vm.state.optJSONObject("target") ?: match
    val scope = rememberCoroutineScope()
    var following by remember { mutableStateOf(true) }
    var wasSending by remember { mutableStateOf(false) }
    val dragged by list.interactionSource.collectIsDraggedAsState()
    val end = turns.size * 2 + if (sending) 1 else 0
    LaunchedEffect(vm.chat, turns.size, sending, vm.state.optString("before"), target) {
        val finished = wasSending && !sending
        wasSending = sending
        if (sending) {
            following = vm.state.optBoolean("follow", true)
            list.scrollToItem(turns.size * 2)
        } else if (turns.isNotEmpty()) {
            when {
                finished && following -> list.scrollToItem(end)
                finished -> Unit // Keep the reader's current anchor as Markdown replaces the stream.
                target != null -> list.scrollToItem(turns.lastIndex * 2 + if (target.optString("side") == "a") 1 else 0)
                else -> list.scrollToItem(turns.lastIndex * 2)
            }
        }
    }
    LaunchedEffect(sending, dragged, following) {
        if (!sending) return@LaunchedEffect
        if (dragged) following = false
        else if (following) snapshotFlow { vm.partial.length }.collect {
            if (following && !list.isScrollInProgress) list.requestScrollToItem(end)
        }
    }
    val awayFromEnd by remember { derivedStateOf { list.canScrollForward } }
    Scaffold(modifier = Modifier.imePadding(), topBar = {
        Row(Modifier.fillMaxWidth().statusBarsPadding().padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
            FilledTonalButton({vm.panel = "accounts"}, Modifier.weight(1f), enabled = idle) {
                Text(active?.getString("name") ?: "账号与备份", maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Text("v${BuildConfig.VERSION_NAME}", Modifier.padding(start = 8.dp),
                style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            TextButton(vm::openHistory, enabled = idle && active != null) { Text("历史") }
            TextButton({vm.view()}, enabled = idle && vm.chat.isNotEmpty()) { Text("新对话") }
        }
    }) { padding ->
        Column(Modifier.padding(padding).fillMaxSize().padding(horizontal = 16.dp)) {
            if (vm.incoming.isNotEmpty()) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text("收到分享的文本", Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
                    TextButton({ vm.panel = "share" }, enabled = idle) { Text("查看分享") }
                    TextButton({ vm.incoming = "" }, enabled = idle) { Text("忽略") }
                }
            }
            if (active != null) {
                val model = vm.state.optString("model").ifBlank { active.getString("model") }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    if (web) WebLaunch(vm, Modifier.weight(1f), idle)
                    else TextButton({
                        if (gpt && !active.optBoolean("ready")) vm.editGPT(active)
                        else {
                            vm.panel="models"
                            if (gpt) vm.execute(command("models", vm.owner))
                        }
                    }, enabled=idle, modifier=Modifier.weight(1f)) {
                        Text((if (gpt && !active.optBoolean("ready")) "ChatGPT · 继续授权" else if (gpt) "ChatGPT 套餐 · " + vm.modelNames.optString(model, model) else model + "  ·  " + active.getString("route")) + " ▾",
                            maxLines=1, overflow=TextOverflow.Ellipsis)
                    }
                    if (!sending && turns.isNotEmpty() && awayFromEnd) {
                        TextButton({ scope.launch { list.scrollToItem(end) } }, enabled = idle) {
                            Text("本页底部 ↓", maxLines = 1)
                        }
                    }
                    val review = vm.state.optJSONObject("context")?.optBoolean("review") == true
                    if (!web || vm.chat.isNotEmpty()) TextButton({vm.panel=if(vm.chat.isEmpty()) "context" else "title"},enabled=idle) {
                        Text(when {
                            review -> "提示词待确认"
                            vm.chat.isEmpty() -> "默认设置"
                            else -> "对话设置"
                        })
                    }
                }
            }
            if (sending) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text(if (following) "正在跟随回复" else "已暂停滚动，回复仍在生成", Modifier.weight(1f),
                        style = MaterialTheme.typography.bodySmall)
                    FilledTonalButton({ following = !following }) {
                        Text(if (following) "暂停跟随" else "继续跟随")
                    }
                }
            } else if (match != null) MatchBar(vm, match)
            else if (!sending && (vm.state.optBoolean("older") || vm.state.optString("before").isNotEmpty())) {
                Row(verticalAlignment=Alignment.CenterVertically) {
                    if (vm.state.optBoolean("older")) TextButton({vm.readPage(turns.first().getString("id"))},
                        enabled=idle){Text("查看更早消息")}
                    if (vm.state.optString("before").isNotEmpty()) TextButton({vm.readPage("")},
                        enabled=idle){Text("回到最新")}
                }
            }
            if (turns.isEmpty() && !sending) {
                Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.Center) {
                    Text(when {
                        active == null -> "My Grok"
                        vm.chat.isNotEmpty() -> "此对话暂无消息"
                        else -> "新对话"
                    }, style = MaterialTheme.typography.headlineLarge)
                    Spacer(Modifier.height(12.dp))
                    if (active != null && vm.chat.isEmpty() && vm.state.optString("folder").length == 32) {
                        Text("将保存到「${vm.state.folderName()}」", style = MaterialTheme.typography.labelLarge,
                            color = MaterialTheme.colorScheme.primary)
                        Spacer(Modifier.height(8.dp))
                    }
                    if (web) {
                        Text("在下方写好提问，点上方「复制提问并打开官网」。在 Grok 中粘贴并发送，再回来点「记回复」。")
                        Spacer(Modifier.height(8.dp))
                        Text("也可以直接录入已有问答。内容明文保存在本机，官网账号和网络由外部应用管理。", style = MaterialTheme.typography.bodySmall)
                    } else if (gpt && active?.optBoolean("ready") != true) {
                        Text(if (active?.optBoolean("signedIn") == true) "尚未授权使用套餐额度" else "登录后可继续使用本地对话")
                        Button({ vm.editGPT(active) }, enabled = idle) { Text("Continue with ChatGPT") }
                    } else if (active?.optBoolean("ready") != true) {
                        Text("使用个人 Grok API Key，按 API 单独计费。可为每个账号设置不同代理。")
                        Spacer(Modifier.height(16.dp))
                        Button({vm.edit(active)}, enabled = idle) { Text(if (active == null) "添加账号" else "补填 API Key") }
                        if (active == null) {
                            ChatGPTEntry(vm, idle)
                            WebEntry(vm, idle)
                            LocalEntry(vm, idle)
                        }
                        if (active == null) TextButton({vm.exportScope="import"}, enabled = idle) { Text("导入备份") }
                    } else if (vm.draft.isEmpty() && vm.files.isEmpty() && vm.chat.isEmpty()) {
                        Text("选择一个开场，补充内容后再发送。", style = MaterialTheme.typography.bodyMedium)
                        Spacer(Modifier.height(12.dp))
                        vm.state.getJSONArray("starters").rows().forEach { starter ->
                            Surface(onClick = {
                                if (vm.draft.isEmpty() && vm.files.isEmpty() && vm.busy.isEmpty()) {
                                    vm.draft = starter.getString("prompt")
                                    focus.requestFocus()
                                }
                            }, enabled = idle, shape = MaterialTheme.shapes.large,
                                color = MaterialTheme.colorScheme.surfaceContainer) {
                                Text(starter.getString("title"), Modifier.fillMaxWidth().padding(16.dp),
                                    style = MaterialTheme.typography.titleMedium)
                            }
                            Spacer(Modifier.height(8.dp))
                        }
                    } else Text("只在本机保存文字草稿。切换对话后，附件需重新选择。")
                }
            } else {
                Box(Modifier.weight(1f).fillMaxWidth()) {
                    LazyColumn(Modifier.fillMaxSize(), state = list) {
                        items(turns.size * 2, key = { i -> turns[i / 2].getString("id") + if (i % 2 == 0) "q" else "a" }) { i ->
                            ConversationMessage(vm, turns[i / 2], if (i % 2 == 0) "q" else "a") { task, name ->
                                vm.pendingFile = task
                                try { attachment.launch(name) }
                                catch (_: Exception) { vm.pendingFile=null; vm.error="无法打开保存位置选择器" }
                            }
                        }
                        if (sending) item(key = "stream") { Turn(vm, vm.draft, vm.partial.ifEmpty { "正在连接…" }) }
                        item(key = "end") { Spacer(Modifier.height(1.dp)) }
                    }
                }
            }
            if(vm.fork.isNotEmpty()) Row(verticalAlignment=Alignment.CenterVertically) {
                Text("将创建新分支，原对话保留", Modifier.weight(1f),style=MaterialTheme.typography.labelMedium)
                TextButton(vm::cancelFork,enabled=idle){Text("取消分支")}
            }
            if(active?.optBoolean("ready")==true && !local && !gpt && !sending) ComposerTools(vm)
            Row(Modifier.padding(vertical = 6.dp),verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(vm.input,{vm.changeInput(it)},Modifier.weight(1f).focusRequester(focus),
                    enabled=idle && active!=null,
                    placeholder={Text(if(web) "输入或粘贴提问" else if(vm.state.optString("before").isNotEmpty()) "发送将继续最新对话" else "输入消息")},maxLines=6,shape=RoundedCornerShape(22.dp))
                Spacer(Modifier.width(8.dp))
                if (sending) FilledTonalButton(vm::cancel) { Text("停止") }
                else if (web) Button({ vm.panel = "record" }, enabled = idle && (vm.draft.isNotBlank() || vm.manualAnswer.isNotEmpty())) {
                    Text(if (vm.manualAnswer.isEmpty()) "记回复" else "续写回复")
                }
                else Button(vm::send,
                    enabled=idle && active?.optBoolean("ready")==true && (vm.draft.isNotBlank() || vm.files.isNotEmpty())) { Text("发送") }
            }
        }
    }
    if (vm.panel.isNotEmpty()) {
        val waitingForLogin = vm.panel == "chatgpt" && vm.busy == "loginGPT"
        val sheet = rememberModalBottomSheetState(skipPartiallyExpanded = true,
            confirmValueChange = { it != SheetValue.Hidden || vm.busy != "loginGPT" })
        ModalBottomSheet(onDismissRequest = { if (idle) vm.dismissPanel() }, sheetState = sheet,
            sheetGesturesEnabled = !waitingForLogin) {
            val panelScroll = key(vm.panel, vm.messageIndex, vm.usage) { rememberScrollState() }
            // Keep login actions above the system clipboard overlay. The editor may have
            // scrolled to its last field, so give the pending request its own scroll position.
            val panelModifier = Modifier.fillMaxWidth()
            val content = if (waitingForLogin) panelModifier.fillMaxHeight(.75f).verticalScroll(rememberScrollState())
                else panelModifier.verticalScroll(panelScroll)
            Column(content.padding(horizontal=20.dp).imePadding(),
                verticalArrangement=Arrangement.spacedBy(8.dp)) {
                when(vm.panel) {
                    "share" -> IncomingText(vm, idle)
                    "chatgpt" -> ChatGPTEditor(vm, idle)
                    "localEdit" -> LocalEditor(vm, idle)
                    "webEdit" -> WebEditor(vm, idle)
                    "record" -> RecordAnswer(vm, idle)
                    "tools" -> ToolSheet(vm)
                    "models" -> ChooseModel(vm)
                    "context" -> ContextSettings(vm)
                    "index" -> key(vm.messageIndex) { MessageIndex(vm) }
                    "find" -> FindPanel(vm)
                    "title" -> {
                        var title by remember { mutableStateOf(vm.state.getString("title")) }
                        Text("对话设置", style=MaterialTheme.typography.headlineSmall)
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            FilledTonalButton({ vm.panel = "find" }, enabled = idle && turns.isNotEmpty()) {
                                Text("查找当前对话")
                            }
                            FilledTonalButton({ vm.loadIndex(false) }, enabled = idle && turns.isNotEmpty()) {
                                Text("对话目录")
                            }
                        }
                        val context = vm.state.getJSONObject("context")
                        if (web) WebShortcut(vm, idle)
                        if (!web) FilledTonalButton({ vm.panel = "context" }, enabled = idle) {
                            Text(if (context.getBoolean("review")) "核对导入的提示词"
                                 else "系统提示词与历史 · ${context.getInt("rounds")} 轮")
                        }
                        OutlinedTextField(title,{title=it},Modifier.fillMaxWidth(),singleLine=true,label={Text("对话标题")})
                        Button({vm.execute(command("rename",vm.owner,vm.chat).put("title",title))},
                            enabled=idle && title.isNotBlank()) { Text("保存标题") }
                        val pinned = vm.state.optBoolean("pinned")
                        FilledTonalButton({
                            vm.execute(command("pin",vm.owner,vm.chat).put("enabled",!pinned))
                        }, enabled=idle) { Text(if(pinned) "取消置顶" else "置顶对话") }
                        Text("可加密导出对话、提示词及代理地址，不含密钥。",style=MaterialTheme.typography.bodySmall)
                        TextButton({vm.exportScope="chat"},enabled=idle){Text("只导出当前对话")}
                        Text("Markdown 包含所有轮次的问答原文，未加密，无法用于恢复。",style=MaterialTheme.typography.bodySmall)
                        TextButton({
                            vm.pendingFile = command("transcript",vm.owner,vm.chat)
                            transcript.launch("my-grok.md")
                        },enabled=idle){Text("导出 Markdown 明文")}
                    }
                    "usage" -> UsagePanel(vm)
                    "preferences" -> PreferencesPanel(vm)
                    "dav" -> WebDav(vm, idle)
                    "labels" -> LabelEditor(vm, idle)
                    "batchProxy" -> BatchProxy(vm, idle)
                    "batchImport" -> BatchImport(vm, idle)
                    "globalSearch" -> GlobalSearch(vm, idle)
                    "importPreview" -> ImportPreviewPanel(vm, idle)
                    "importReview" -> ImportReviewPanel(vm, idle)
                    "accounts" -> {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text("账号与备份", Modifier.weight(1f), style = MaterialTheme.typography.headlineSmall)
                            FilledTonalButton({ vm.exportScope = "import" }, enabled = idle) { Text("导入备份") }
                        }
                        if (vm.importReview != null) FilledTonalButton(
                            { vm.panel = "importReview" }, enabled = idle
                        ) { Text("查看上次导入") }
                        if (active != null) Row(Modifier.horizontalScroll(rememberScrollState()),
                            horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            FilledTonalButton({ vm.panel = "preferences" }, enabled = idle) { Text("外观与快捷开场") }
                            if (!web && !local) FilledTonalButton({ vm.loadUsage() }, enabled = idle) { Text("用量统计") }
                        }
                        if (gpt) FilledTonalButton({ vm.exportScope = "syncHistory" }, enabled = idle) {
                            Text("同步 ChatGPT 历史")
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            FilledTonalButton({ vm.panel = "dav" }, enabled = idle) { Text("WebDAV 同步") }
                            TextButton({ vm.exportScope = "config" }, enabled = idle && active != null) { Text("仅导出配置") }
                        }
                        AccountList(vm, idle)
                        Text("支持 Native JSON 和旧版 My Grok ZIP。保留问答版本，可选恢复旧附件。",style=MaterialTheme.typography.bodySmall)
                        Text("完整备份含对话，导入会追加账号。配置文件仅按 ID 合并账号设置。两者均排除密钥，可加密。",style=MaterialTheme.typography.bodySmall)
                        Row(Modifier.horizontalScroll(rememberScrollState())) {
                            TextButton({vm.exportScope="account"},enabled=idle && active!=null){Text("导出此账号")}
                            TextButton({vm.exportScope="all"},enabled=idle && active!=null){Text("导出全部")}
                        }
                    }
                    "history" -> HistoryPanel(vm) { format ->
                        when (format) {
                            HistoryFormat.JSON -> historyJson.launch("my-grok-history.json")
                            HistoryFormat.MARKDOWN -> historyMarkdown.launch("my-grok-history.md")
                        }
                    }
                    "edit" -> Editor(vm, idle)
                    else -> {
                        Text(when(vm.panel) {
                            "deleteAccount" -> if (vm.editing?.optBoolean("web") == true)
                                "删除「${vm.editing?.getString("name")}」中的全部本地记录？官网内容不受影响。"
                                else "删除「${vm.editing?.getString("name")}」、用量统计及全部本地对话？"
                            "logout" -> if (vm.editing?.optBoolean("chatgpt") == true) "撤销此 ChatGPT 授权并退出？本地对话将保留。" else "清除「${vm.editing?.getString("name")}」的 API Key 和代理密码？本地对话将保留。"
                            else -> "永久删除此对话？"
                        })
                        Row {
                            TextButton(vm::closeAccountEditor,enabled=idle){Text("取消")}
                            Button({
                                val id=vm.editing!!.getString("id")
                                val cmd = if (vm.panel == "deleteChat") command(vm.panel, vm.owner, id)
                                    else command(vm.panel, id).apply {
                                        if (id != vm.owner) put("returnOwner", vm.owner).put("chat", vm.chat)
                                    }
                                vm.execute(cmd)
                            },enabled=idle){Text(if(vm.panel=="logout") "确认退出" else "确认删除")}
                        }
                    }
                }
                Spacer(Modifier.height(24.dp))
            }
        }
    }
    if (vm.error.isNotEmpty()) {
        val retry = vm.retry
        val sendingAgain = retry?.optString("op") == "send"
        AlertDialog(onDismissRequest = vm::dismissFailure, text = {
            Text(vm.error + if (sendingAgain && !local) "\n\n上次请求可能已计费。重新发送会发起新请求，可能再次计费。" else "")
        }, confirmButton = {
            if (vm.planLimited) TextButton({ vm.dismissFailure(); vm.managePlan() }) { Text("管理套餐用量") }
            else if (retry == null) TextButton(vm::dismissFailure) { Text("知道了") }
            else TextButton(vm::retryRequest, enabled = idle) { Text(if (sendingAgain) "重新发送" else "重试获取模型") }
        }, dismissButton = {
            if (retry != null || vm.planLimited) TextButton(vm::dismissFailure) { Text(if (sendingAgain) "保留草稿" else "取消") }
        })
    }
}

@Composable private fun Turn(vm: Client,q:String,a:String) {
    Column(Modifier.fillMaxWidth().padding(vertical=8.dp),verticalArrangement=Arrangement.spacedBy(14.dp)){
        Surface(Modifier.align(Alignment.End).fillMaxWidth(.88f),shape=RoundedCornerShape(24.dp),
            color=MaterialTheme.colorScheme.primaryContainer) {
            SelectionContainer { Text(q,Modifier.padding(16.dp), style = vm.readingStyle()) }
        }
        SelectionContainer { Text(a, style = vm.readingStyle()) }
    }
}
