package dev.mygrok.nativeapp

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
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
    val rows = state.getJSONArray("chats").rows()
    val page = state.getInt("page")
    val query = state.optString("search")
    var search by remember(vm.owner, query) { mutableStateOf(query) }
    var selecting by remember(state) { mutableStateOf(false) }
    var selected by remember(state) { mutableStateOf(emptySet<String>()) }
    var dialog by remember(state) { mutableStateOf("") }
    var name by remember(state) { mutableStateOf("") }

    fun submit(action: String, target: String = folder) {
        val command = command("organize", vm.owner, vm.chat).put("action", action).put("folder", target)
            .put("before", state.optString("before")).put("search", query)
        if (action == "rename" || action == "create") command.put("name", name.trim())
        if (selected.isNotEmpty() && (action == "move" || action == "create"))
            command.put("ids", JSONArray(selected.toList()))
        vm.execute(command)
    }
    fun create() { name = ""; dialog = "create" }

    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(if (selecting) "已选 ${selected.size} 条" else "对话历史", Modifier.weight(1f),
            style = MaterialTheme.typography.headlineSmall)
        if (!selecting) TextButton({ vm.loadIndex(true) }, enabled = idle) { Text("消息收藏") }
        TextButton({ selecting = !selecting; selected = emptySet() }, enabled = idle && rows.isNotEmpty()) {
            Text(if (selecting) "取消选择" else "批量整理")
        }
    }
    if (!selecting) FilledTonalButton({ vm.panel = "globalSearch" }, enabled = idle) { Text("全局搜索") }
    if (!selecting && vm.current?.optBoolean("chatgpt") == true) {
        FilledTonalButton({ vm.exportScope = "syncHistory" }, enabled = idle) { Text("同步 ChatGPT 历史") }
    }
    if (selecting) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            TextButton({
                selected = if (selected.size == rows.size) emptySet() else rows.map { it.getString("id") }.toSet()
            }, enabled = idle) { Text(if (selected.size == rows.size) "清空选择" else "全选本页") }
            Spacer(Modifier.weight(1f))
            Button({ dialog = "move" }, enabled = idle && selected.isNotEmpty()) { Text("移动到…") }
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
                label = { Text("搜索标题或正文") })
            TextButton({ vm.history(search) }, enabled = idle) { Text("搜索") }
            if (search.isNotEmpty() || query.isNotEmpty())
                TextButton({ search = ""; vm.history("") }, enabled = idle) { Text("清除") }
        }
    }
    if (rows.isEmpty()) Text(when {
        query.isNotEmpty() -> "当前范围没有匹配的对话"
        folder.isEmpty() -> "此账号暂无对话"
        else -> "这里暂无对话。可切到「全部」后批量移入。"
    })
    rows.forEach { row ->
        val id = row.getString("id")
        val marked = if (id == vm.chat) (vm.draft.isNotEmpty() || vm.manualAnswer.isNotEmpty()) || vm.fork.isNotEmpty() else row.optBoolean("hasDraft")
        val details = buildList {
            if (marked) add("草稿")
            if (row.optBoolean("pinned")) add("已置顶")
            if (folder.isEmpty() && row.optString("folder").isNotEmpty()) add(label(row.getString("folder")))
            add(if (vm.current?.optBoolean("web") == true) "官网记录" else row.getString("model"))
        }.joinToString(" · ")
        Surface(onClick = {
            if (selecting) selected = if (id in selected) selected - id else selected + id
            else vm.view(vm.owner, id)
        }, enabled = idle, shape = MaterialTheme.shapes.large, color = if (id in selected)
            MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh) {
            Row(Modifier.fillMaxWidth().padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                if (selecting) Checkbox(id in selected, onCheckedChange = null, modifier = Modifier.padding(end = 12.dp))
                Column(Modifier.weight(1f)) {
                    Text(row.getString("title"), maxLines = 1, overflow = TextOverflow.Ellipsis,
                        style = MaterialTheme.typography.titleMedium)
                    Text(details, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
                }
                if (!selecting) TextButton({ vm.editing = row; vm.panel = "deleteChat" }, enabled = idle) { Text("删除") }
            }
        }
    }
    if (!selecting) Row {
        if (page > 0) TextButton({ vm.history(query, page - 1) }, enabled = idle) { Text("上一页") }
        if (state.optBoolean("more")) TextButton({ vm.history(query, page + 1) }, enabled = idle) { Text("下一页") }
    }

    if (dialog.isEmpty()) return
    val choosing = dialog == "move" || dialog == "filter"
    val deleting = dialog == "delete"
    val valid = name.isNotBlank() && name.trim().encodeToByteArray().size <= 96
    AlertDialog(onDismissRequest = { if (idle) dialog = "" }, title = {
        Text(when (dialog) {
            "filter" -> "查看文件夹"
            "move" -> "移动 ${selected.size} 条对话"
            "delete" -> "删除「${label(folder)}」？"
            "rename" -> "重命名文件夹"
            else -> if (selecting) "新建并移动" else "新建文件夹"
        })
    }, text = {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            when {
                choosing -> {
                    if (dialog == "move") TextButton(::create, enabled = idle) { Text("新建并移动") }
                    val choices = (if (dialog == "filter") listOf("") else emptyList()) + "-" + folders.keys
                    choices.forEach { id ->
                        val count = folders[id]?.getInt("count")
                        Surface(onClick = { submit(if (dialog == "move") "move" else "select", id) }, enabled = idle,
                            shape = MaterialTheme.shapes.medium, color = if (dialog == "filter" && id == folder)
                                MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surface) {
                            Row(Modifier.fillMaxWidth().padding(14.dp)) {
                                Text(label(id), Modifier.weight(1f))
                                if (count != null) Text(count.toString())
                            }
                        }
                    }
                }
                deleting -> Text("其中的对话和草稿都会保留，对话将移回「未分类」。")
                else -> OutlinedTextField(name, { name = it }, enabled = idle, singleLine = true,
                    label = { Text("文件夹名称") }, isError = name.isNotEmpty() && !valid,
                    supportingText = { Text("最多 96 个 UTF-8 字节") })
            }
        }
    }, confirmButton = {
        if (!choosing) Button({ submit(dialog, if (dialog == "create") "" else folder) },
            enabled = idle && (deleting || valid)) { Text(if (deleting) "确认删除" else "保存文件夹") }
    }, dismissButton = { TextButton({ dialog = "" }, enabled = idle) { Text("取消") } })
}
