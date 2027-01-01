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
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.saveable.rememberSaveable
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

internal enum class HistoryFormat(val op: String) { JSON("export"), MARKDOWN("transcript") }

private enum class HistoryFilter(val value: String, val label: String) {
    ALL("", "全部状态"), DRAFT("draft", "含草稿"), PINNED("pinned", "已置顶"), MARKED("marked", "含收藏")
}

private val historySelectionSaver = listSaver<Set<String>, String>(save = { it.toList() }, restore = { it.toSet() })

@Composable private fun HistoryExportDialog(
    chosen: List<JSONObject>,
    enabled: Boolean,
    dismiss: () -> Unit,
    backup: () -> Unit,
    markdown: () -> Unit,
) {
    AlertDialog(onDismissRequest = dismiss,
        title = { Text("导出 ${chosen.size} 条对话") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("按本页显示顺序保存为一个文件。草稿和未发送的附件不会导出。")
                Text("JSON 备份可恢复对话，可设置密码并包含已恢复的附件原件。",
                    style = MaterialTheme.typography.bodySmall)
                Text("Markdown 明文包含问答原文，未加密，不含附件，不能用于恢复。",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                Surface(shape = MaterialTheme.shapes.medium, color = MaterialTheme.colorScheme.surfaceContainerHigh) {
                    Column(Modifier.fillMaxWidth().padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        chosen.forEachIndexed { index, row ->
                            Text("${index + 1}. ${row.getString("title")}", style = MaterialTheme.typography.bodySmall,
                                maxLines = 2, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
            }
        },
        confirmButton = {
            Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Button(backup, Modifier.fillMaxWidth(), enabled = enabled) { Text("JSON 备份") }
                FilledTonalButton(markdown, Modifier.fillMaxWidth(), enabled = enabled) { Text("Markdown 明文") }
            }
        },
        dismissButton = { TextButton(dismiss) { Text("取消") } })
}

@OptIn(ExperimentalLayoutApi::class)
@Composable internal fun HistoryPanel(vm: Client, launch: (HistoryFormat) -> Unit) {
    val state = vm.state
    val idle = vm.busy.isEmpty() && !vm.awaitingHistoryFile
    val historyFilter = state.optString("historyFilter")
    val folder = state.getString("folder")
    val folders = remember(state) { state.getJSONArray("folders").rows().associateBy { it.getString("id") } }
    fun label(id: String) = when (id) {
        "" -> "全部"
        "-" -> "未分类"
        else -> folders[id]?.getString("name").orEmpty()
    }
    val rows = remember(state) { state.getJSONArray("chats").rows() }
    val ids = remember(state) { rows.map { it.getString("id") }.toSet() }
    val web = remember(state) { vm.current?.optBoolean("web") == true }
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
    var search by rememberSaveable(vm.owner, query) { mutableStateOf(query) }
    val term = search.trim()
    val tooLong = term.encodeToByteArray().size > 256
    val canSearch = idle && !tooLong && (term.isNotEmpty() || query.isNotEmpty())
    // The rows still belong to the committed query until a new snapshot arrives.
    val currentResults = idle && term == query
    var selecting by rememberSaveable(state) { mutableStateOf(false) }
    var selected by rememberSaveable(state, stateSaver = historySelectionSaver) { mutableStateOf(emptySet<String>()) }
    val chosen = remember(rows, selected) { rows.filter { it.getString("id") in selected } }
    val hasSelection = currentResults && chosen.size in 1..50 && chosen.size == selected.size
    val pinnedCount = chosen.count { it.optBoolean("pinned") }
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
    fun submit(action: String, target: String = folder, filter: String = query,
        status: String = historyFilter, pin: Boolean = false) {
        if (!idle || (action != "select" && !currentResults)) return
        if ((action == "pin" || action == "move") && !hasSelection) return
        val command = command("organize", vm.owner, vm.chat).put("action", action).put("folder", target)
            .put("before", state.optString("before")).put("search", filter).put("historyFilter", status)
        if (action == "rename" || action == "create") command.put("name", name.trim())
        if (action == "pin") command.put("enabled", pin)
        if (hasSelection && (action == "move" || action == "create" || action == "pin"))
            command.put("ids", JSONArray(chosen.map { it.getString("id") }))
        vm.execute(command)
    }
    fun resetFilters() {
        focus.clearFocus()
        search = ""
        if (folder.isEmpty()) vm.history("", historyFilter = "") else submit("select", "", "", "")
    }
    fun export(format: HistoryFormat, password: String = "", originals: Boolean = false) {
        if (!hasSelection || !selecting) return
        dialog = ""
        vm.startHistoryExport(state, selected, format, password, originals, launch)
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
            }, enabled = currentResults) { Text(if (selected == ids) "清空选择" else "全选本页") }
            Spacer(Modifier.weight(1f))
            Button({ dialog = "move" }, enabled = hasSelection) { Text("移动到…") }
        }
        FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            TextButton({ submit("pin", pin = true) }, enabled = hasSelection && pinnedCount < chosen.size) { Text("置顶") }
            TextButton({ submit("pin", pin = false) }, enabled = hasSelection && pinnedCount > 0) { Text("取消置顶") }
            FilledTonalButton({ dialog = "export" }, enabled = hasSelection) { Text("导出所选") }
        }
        if (vm.busy == "export" || vm.busy == "transcript") {
            Text("正在导出所选对话…", style = MaterialTheme.typography.labelLarge)
            LinearProgressIndicator(Modifier.fillMaxWidth())
        }
        if (drafts.isNotEmpty()) Row(verticalAlignment = Alignment.CenterVertically) {
            Text("本页有 ${drafts.size} 条含草稿，已选 $selectedDrafts 条", Modifier.weight(1f),
                style = MaterialTheme.typography.bodySmall)
            TextButton({ selected = ids - drafts }, enabled = currentResults && ids.size > drafts.size) { Text("仅选无草稿") }
        }
    } else {
        Row(verticalAlignment = Alignment.CenterVertically) {
            FilledTonalButton({ dialog = "filter" }, Modifier.weight(1f), enabled = currentResults) {
                Text(label(folder) + "  ▾", maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            TextButton(::create, enabled = currentResults) { Text("新建文件夹") }
        }
        if (folder.isNotEmpty() && folder != "-") {
            Row(Modifier.horizontalScroll(rememberScrollState())) {
                TextButton({ name = label(folder); dialog = "rename" }, enabled = currentResults) { Text("重命名") }
                TextButton({ dialog = "delete" }, enabled = currentResults) { Text("删除文件夹") }
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(search, { search = it }, Modifier.weight(1f), singleLine = true, enabled = idle,
                label = { Text("搜索标题或正文", maxLines = 1, overflow = TextOverflow.Ellipsis) }, isError = tooLong,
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
        FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            HistoryFilter.entries.forEach { option ->
                FilterChip(historyFilter == option.value, {
                    focus.clearFocus()
                    if (option.value != historyFilter) vm.history(query, historyFilter = option.value)
                }, { Text(option.label) }, enabled = currentResults)
            }
        }
    }
    val showReset = !selecting && (query.isNotEmpty() || folder.isNotEmpty() || historyFilter.isNotEmpty())
    if (showReset || page > 0 || more) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            val prefix = if (page > 0 || more) "第 ${page + 1} 页 · " else ""
            Text("${prefix}本页 ${rows.size} 条", Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
            if (showReset) TextButton(::resetFilters, enabled = idle) { Text("重置筛选") }
        }
    }
    if (rows.isEmpty()) {
        Text(when {
            page > 0 -> "本页暂无对话"
            query.isNotEmpty() || historyFilter.isNotEmpty() -> "当前范围没有匹配的对话"
            folder.isEmpty() -> "此账号暂无对话"
            else -> "这里暂无对话。可切到「全部」后批量移入。"
        }, Modifier.bringIntoViewRequester(firstResult))
    }
    rows.forEachIndexed { index, row ->
        val id = row.getString("id")
        val checked = id in selected
        val details = buildList {
            if (id in drafts) add("草稿")
            if (row.optBoolean("pinned")) add("已置顶")
            if (row.optBoolean("marked")) add("含收藏")
            add("${row.optLong("turnCount")} 轮问答")
            if (folder.isEmpty() && row.optString("folder").isNotEmpty()) add(label(row.getString("folder")))
            add(if (web) "官网记录" else row.getString("model"))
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
                    Text(row.getString("title"), maxLines = 2, overflow = TextOverflow.Ellipsis,
                        style = MaterialTheme.typography.titleMedium)
                    Text(details, maxLines = 2, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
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
    if (dialog == "export" || dialog == "backup") {
        if (dialog == "backup") {
            BackupPassword(importing = false, config = false, dismiss = { dialog = "" },
                historyCount = chosen.size) { password, originals ->
                export(HistoryFormat.JSON, password, originals)
            }
        } else {
            HistoryExportDialog(chosen, enabled = hasSelection, dismiss = { dialog = "" },
                backup = { dialog = "backup" }, markdown = { export(HistoryFormat.MARKDOWN) })
        }
        return
    }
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
