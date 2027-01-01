package dev.mygrok.nativeapp

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONArray
import org.json.JSONObject

internal fun JSONObject.folderName(id: String = optString("folder")): String {
    if (id.isEmpty()) return "全部"
    if (id == "-") return "未分类"
    return getJSONArray("folders").rows().firstOrNull { it.getString("id") == id }?.getString("name").orEmpty()
}

@Composable internal fun HistoryPanel(vm: Client) {
    val state = vm.state
    val idle = vm.busy.isEmpty()
    val folder = state.getString("folder")
    val folders = remember(state) { state.getJSONArray("folders").rows().associateBy { it.getString("id") } }
    fun label(id: String) = when (id) {
        "" -> "全部"
        "-" -> "未分类"
        else -> folders[id]?.getString("name").orEmpty()
    }
    val rows = remember(state) { state.getJSONArray("chats").rows() }
    val ids = remember(state) { rows.map { it.getString("id") }.toSet() }
    val currentDraft = vm.draft.isNotEmpty() || vm.manualAnswer.isNotEmpty() || vm.fork.isNotEmpty()
    val drafts = remember(state, vm.chat, currentDraft) {
        rows.mapNotNull { row ->
            val id = row.getString("id")
            id.takeIf { if (id == vm.chat) currentDraft else row.optBoolean("hasDraft") }
        }.toSet()
    }
    val page = state.getInt("page")
    val more = state.optBoolean("more")
    val query = state.optString("search")
    val focus = LocalFocusManager.current
    var search by remember(vm.owner, query) { mutableStateOf(query) }
    val term = search.trim()
    val tooLong = term.encodeToByteArray().size > 256
    val canSearch = idle && !tooLong && (term.isNotEmpty() || query.isNotEmpty())
    // The rows still belong to the committed query until a new snapshot arrives.
    val currentResults = idle && term == query
    var selecting by remember(state) { mutableStateOf(false) }
    var selected by remember(state) { mutableStateOf(emptySet<String>()) }
    var dialog by remember(state) { mutableStateOf("") }
    var name by remember(state) { mutableStateOf("") }
    var pending by remember(state) { mutableStateOf<JSONObject?>(null) }
    val selectedDrafts = selected.count { it in drafts }
    val firstResult = remember { BringIntoViewRequester() }
    var lastPage by remember { mutableIntStateOf(page) }
    LaunchedEffect(page) {
        if (lastPage != page) {
            lastPage = page
            withFrameNanos { }
            firstResult.bringIntoView()
        }
    }

    fun runSearch() {
        if (!canSearch) return
        focus.clearFocus()
        search = term
        vm.history(term)
    }
    fun clearSearch() {
        focus.clearFocus()
        search = ""
        if (query.isNotEmpty()) vm.history("")
    }
    fun submit(action: String, target: String = folder, filter: String = query) {
        val command = command("organize", vm.owner, vm.chat).put("action", action).put("folder", target)
            .put("before", state.optString("before")).put("search", filter)
        if (action == "rename" || action == "create") command.put("name", name.trim())
        if (selected.isNotEmpty() && (action == "move" || action == "create"))
            command.put("ids", JSONArray(selected.toList()))
        vm.execute(command)
    }
    fun create() { name = ""; dialog = "create" }
    fun toggleSelection() {
        focus.clearFocus()
        selecting = !selecting
        selected = emptySet()
    }
    BackHandler(enabled = selecting && dialog.isEmpty() && idle, onBack = ::toggleSelection)

    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(if (selecting) "已选 ${selected.size} 条" else "对话历史", Modifier.weight(1f),
            style = MaterialTheme.typography.headlineSmall)
        if (!selecting) TextButton({ vm.loadIndex(true) }, enabled = idle) { Text("消息收藏") }
        TextButton(::toggleSelection, enabled = idle && (selecting || (currentResults && rows.isNotEmpty()))) {
            Text(if (selecting) "取消选择" else "批量整理")
        }
    }
    if (!selecting) Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        FilledTonalButton({ vm.panel = "globalSearch" }, enabled = idle) { Text("全局搜索") }
        if (vm.current?.optBoolean("chatgpt") == true)
            FilledTonalButton({ vm.exportScope = "syncHistory" }, enabled = idle) { Text("同步 ChatGPT 历史") }
    }
    if (selecting) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            TextButton({
                selected = if (selected == ids) emptySet() else ids
            }, enabled = idle) { Text(if (selected == ids) "清空选择" else "全选本页") }
            Spacer(Modifier.weight(1f))
            Button({ dialog = "move" }, enabled = idle && selected.isNotEmpty()) { Text("移动到…") }
        }
        if (drafts.isNotEmpty()) Row(verticalAlignment = Alignment.CenterVertically) {
            Text("本页有 ${drafts.size} 条含草稿，已选 $selectedDrafts 条", Modifier.weight(1f),
                style = MaterialTheme.typography.bodySmall)
            TextButton({ selected = ids - drafts }, enabled = idle && ids.size > drafts.size) { Text("仅选无草稿") }
        }
    } else {
        Row(verticalAlignment = Alignment.CenterVertically) {
            FilledTonalButton({ dialog = "filter" }, Modifier.weight(1f), enabled = idle) {
                Text(label(folder) + "  ▾", maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            TextButton(::create, enabled = idle) { Text("新建文件夹") }
        }
        if (folder.isNotEmpty() && folder != "-") {
            Row(Modifier.horizontalScroll(rememberScrollState())) {
                TextButton({ name = label(folder); dialog = "rename" }, enabled = idle) { Text("重命名") }
                TextButton({ dialog = "delete" }, enabled = idle) { Text("删除文件夹") }
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(search, { search = it }, Modifier.weight(1f), singleLine = true, enabled = idle,
                label = { Text("搜索标题或正文") }, isError = tooLong,
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                keyboardActions = KeyboardActions(onSearch = { runSearch() }),
                trailingIcon = {
                    if (search.isNotEmpty() || query.isNotEmpty())
                        TextButton(::clearSearch, enabled = idle) { Text("清除") }
                })
            TextButton(::runSearch, enabled = canSearch) { Text("搜索") }
        }
        if (tooLong) Text("最多 256 个 UTF-8 字节", color = MaterialTheme.colorScheme.error,
            style = MaterialTheme.typography.bodySmall)
        else if (idle && term != query) Text("搜索词已更改，点击「搜索」更新结果。",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    if (page > 0 || more) Text("第 ${page + 1} 页 · 本页 ${rows.size} 条", style = MaterialTheme.typography.labelLarge)
    if (rows.isEmpty()) {
        Text(when {
            page > 0 -> "本页暂无对话"
            query.isNotEmpty() -> "当前范围没有匹配的对话"
            folder.isEmpty() -> "此账号暂无对话"
            else -> "这里暂无对话。可切到「全部」后批量移入。"
        }, Modifier.bringIntoViewRequester(firstResult))
        if (query.isNotEmpty() || folder.isNotEmpty()) TextButton({
            focus.clearFocus()
            search = ""
            if (folder.isEmpty()) vm.history("") else submit("select", "", "")
        }, enabled = idle) { Text("重置筛选") }
    }
    rows.forEachIndexed { index, row ->
        val id = row.getString("id")
        val marked = id in drafts
        val checked = id in selected
        val details = buildList {
            if (marked) add("草稿")
            if (row.optBoolean("pinned")) add("已置顶")
            if (folder.isEmpty() && row.optString("folder").isNotEmpty()) add(label(row.getString("folder")))
            add(if (vm.current?.optBoolean("web") == true) "官网记录" else row.getString("model"))
        }.joinToString(" · ")
        Surface(onClick = {
            if (selecting) selected = if (checked) selected - id else selected + id
            else if (id != vm.chat && vm.hasPendingExtras) pending = row
            else vm.view(vm.owner, id)
        }, modifier = (if (index == 0) Modifier.bringIntoViewRequester(firstResult) else Modifier)
            .semantics { if (selecting) this.selected = checked },
            enabled = currentResults, shape = MaterialTheme.shapes.large, color = if (checked)
            MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh) {
            Row(Modifier.fillMaxWidth().padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                if (selecting) Checkbox(checked, onCheckedChange = null, modifier = Modifier.padding(end = 12.dp))
                Column(Modifier.weight(1f)) {
                    Text(row.getString("title"), maxLines = 1, overflow = TextOverflow.Ellipsis,
                        style = MaterialTheme.typography.titleMedium)
                    Text(details, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
                }
                if (!selecting) TextButton({ vm.editing = row; vm.panel = "deleteChat" },
                    enabled = currentResults) { Text("删除") }
            }
        }
    }
    if (!selecting && (page > 0 || more)) Row(Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
        TextButton({ vm.history(query, page - 1) }, enabled = currentResults && page > 0) { Text("上一页") }
        Text("第 ${page + 1} 页", style = MaterialTheme.typography.labelMedium)
        TextButton({ vm.history(query, page + 1) }, enabled = currentResults && more) { Text("下一页") }
    }

    pending?.let { row ->
        SwitchWarning(row.getString("title"), { pending = null }) {
            pending = null
            vm.view(vm.owner, row.getString("id"))
        }
    }
    if (dialog.isEmpty()) return
    val choosing = dialog == "move" || dialog == "filter"
    val deleting = dialog == "delete"
    val trimmed = name.trim()
    val valid = trimmed.isNotEmpty() && trimmed.encodeToByteArray().size <= 96 &&
        trimmed != "全部" && trimmed != "未分类" && trimmed.none { it.code < 32 || it.code == 127 }
    fun dismissDialog() { if (idle) dialog = if (dialog == "create" && selecting) "move" else "" }
    AlertDialog(onDismissRequest = ::dismissDialog, title = {
        Text(when (dialog) {
            "filter" -> "查看文件夹"
            "move" -> "移动 ${selected.size} 条对话"
            "delete" -> "删除「${label(folder)}」？"
            "rename" -> "重命名文件夹"
            else -> if (selecting) "新建并移动" else "新建文件夹"
        })
    }, text = {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            if (selecting && selectedDrafts > 0)
                Text("其中 $selectedDrafts 条含草稿，移动后草稿会保留。",
                    style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.primary)
            when {
                choosing -> {
                    if (dialog == "move") TextButton(::create, enabled = idle) { Text("新建并移动") }
                    val choices = (if (dialog == "filter") listOf("") else emptyList()) + "-" + folders.keys
                    val currentFolder = if (dialog == "move") rows.filter { it.getString("id") in selected }
                        .map { it.optString("folder").ifEmpty { "-" } }.distinct().singleOrNull() else null
                    choices.forEach { id ->
                        val count = folders[id]?.getInt("count")
                        Surface(onClick = { submit(if (dialog == "move") "move" else "select", id) },
                            enabled = idle && id != currentFolder,
                            shape = MaterialTheme.shapes.medium, color = if (dialog == "filter" && id == folder)
                                MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surface) {
                            Row(Modifier.fillMaxWidth().padding(14.dp)) {
                                Text(label(id), Modifier.weight(1f))
                                if (id == currentFolder) Text("已在此处")
                                else if (count != null) Text(count.toString())
                            }
                        }
                    }
                }
                deleting -> Text("其中的对话和草稿都会保留，对话将移回「未分类」。")
                else -> OutlinedTextField(name, { name = it }, enabled = idle, singleLine = true,
                    label = { Text("文件夹名称") }, isError = name.isNotEmpty() && !valid,
                    supportingText = { Text(if (trimmed == "全部" || trimmed == "未分类")
                        "不能使用「全部」或「未分类」" else "最多 96 个 UTF-8 字节") })
            }
        }
    }, confirmButton = {
        if (!choosing) Button({ submit(dialog, if (dialog == "create") "" else folder) },
            enabled = idle && (deleting || valid)) { Text(if (deleting) "确认删除" else "保存文件夹") }
    }, dismissButton = { TextButton(::dismissDialog, enabled = idle) { Text("取消") } })
}
