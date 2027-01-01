package dev.mygrok.nativeapp

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.Saver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject

private enum class PreviewFilter(val title: String) {
    ALL("全部"), SELECTED("已选"), ATTENTION("需注意")
}

private fun JSONObject.previewText(key: String) = if (isNull(key)) "" else optString(key).trim()

private class PreviewAccount(source: JSONObject) {
    val index = source.getInt("index")
    val name = source.getString("name")
    val previousName = source.previewText("previousName")
    val model = source.previewText("model")
    val action = source.getString("action")
    val problem = source.previewText("problem")
    val chats = source.optLong("chats")
    val turns = source.optLong("turns")
    val hasPrompt = source.optBoolean("hasPrompt")
    // The core report contains a validated scheme, host and port only. Keep the protocol visible.
    val proxy = source.previewText("proxy")
    val hasProxy = proxy.isNotEmpty()
    val selectable = action == "add" || action == "rename" || action == "merge" || action == "same"
    val attention = !selectable || action == "rename" || action == "merge" || hasProxy || hasPrompt || problem.isNotEmpty()
    val operation = when (action) {
        "add" -> "新增"
        "rename" -> "同名追加"
        "merge" -> "合并设置"
        "same" -> "无变化"
        else -> "不可导入"
    }
    private val type = source.getString("type")
    val kind = when (type) {
        "web" -> "官网记录"
        "local" -> "本地模型"
        "chatgpt" -> "ChatGPT"
        "api" -> "Grok API"
        else -> type
    }
    val flags = listOfNotNull(if (hasProxy) "含代理地址" else null, if (hasPrompt) "含系统提示词" else null)
        .joinToString(" · ")
    private val fields = listOf(name, previousName, model, type, kind, operation, flags, proxy, problem)
    fun matches(word: String) = fields.any { it.contains(word, ignoreCase = true) }
}

private val previewSelectionSaver = Saver<Set<Int>, IntArray>(save = { it.toIntArray() }, restore = { it.toSet() })

@Composable internal fun ImportPreviewPanel(vm: Client, idle: Boolean) {
    val report = vm.importPreview ?: return
    // A new file gets a fresh selection. Rotation restores only UI state, never the report itself.
    key(report.getString("receipt")) {
        val accounts = remember(report) { report.getJSONArray("items").rows().map(::PreviewAccount) }
        PreviewContent(accounts, report.getString("importKind") == "config", idle, vm.hasPendingExtras,
            cancel = { vm.cancelImportPreview() }, confirm = { vm.confirmImport(it) })
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable private fun PreviewContent(
    accounts: List<PreviewAccount>,
    config: Boolean,
    idle: Boolean,
    pendingExtras: Boolean,
    cancel: () -> Unit,
    confirm: (List<Int>) -> Unit,
) {
    val available = remember(accounts) { accounts.filter { it.selectable }.map { it.index }.toSet() }
    val additions = remember(accounts) { accounts.filter { it.action == "add" }.map { it.index }.toSet() }
    var checked by rememberSaveable(stateSaver = previewSelectionSaver) { mutableStateOf(available) }
    var query by rememberSaveable { mutableStateOf("") }
    var filter by rememberSaveable { mutableStateOf(PreviewFilter.ALL) }
    val list = rememberLazyListState()
    val focus = LocalFocusManager.current
    val chosen = remember(accounts, checked) { accounts.filter { it.selectable && it.index in checked } }
    val results = remember(accounts, query, filter, checked) {
        val words = query.trim().split(Regex("\\s+")).filter(String::isNotEmpty)
        accounts.filter { item ->
            val included = when (filter) {
                PreviewFilter.ALL -> true
                PreviewFilter.SELECTED -> item.selectable && item.index in checked
                PreviewFilter.ATTENTION -> item.attention
            }
            included && words.all(item::matches)
        }
    }
    fun search(value: String) {
        query = value
        list.requestScrollToItem(0)
    }
    fun show(value: PreviewFilter) {
        focus.clearFocus()
        filter = value
        list.requestScrollToItem(0)
    }
    fun select(ids: Set<Int>) {
        focus.clearFocus()
        checked = ids
        list.requestScrollToItem(0)
    }

    Text(if (config) "合并配置预览" else "追加备份预览", Modifier.semantics { heading() },
        style = MaterialTheme.typography.headlineSmall)
    Text(if (config) "同一 ID 的账号会更新本机设置，保留已有对话。其他账号将新增。"
        else "备份会追加账号和对话。同名账号将自动加序号，重复导入会产生多份副本。",
        style = MaterialTheme.typography.bodyMedium)
    if (accounts.isNotEmpty()) {
        OutlinedTextField(query, ::search, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
            label = { Text("搜索账号、模型或类型", maxLines = 1, overflow = TextOverflow.Ellipsis) },
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
            keyboardActions = KeyboardActions(onSearch = { focus.clearFocus() }),
            trailingIcon = { if (query.isNotEmpty()) TextButton({ search("") }, enabled = idle) { Text("清除") } })
        FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            PreviewFilter.entries.forEach { option ->
                FilterChip(filter == option, { show(option) }, { Text(option.title) }, enabled = idle)
            }
        }
        FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            TextButton({ select(available) }, enabled = idle && available.isNotEmpty()) { Text("全选可用") }
            TextButton({ select(additions) }, enabled = idle && additions.isNotEmpty()) { Text("仅新增") }
            TextButton({ select(emptySet()) }, enabled = idle && chosen.isNotEmpty()) { Text("清空") }
        }
        val blocked = accounts.size - available.size
        Text(buildList {
            add("显示 ${results.size} / ${accounts.size} 个账号")
            if (blocked > 0) add("$blocked 个不可导入")
            if (filter != PreviewFilter.ALL || query.isNotBlank()) add("批量选择作用于整份文件")
        }.joinToString(" · "), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    if (accounts.isEmpty()) Text("文件中没有账号")
    else if (results.isEmpty()) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text("没有匹配的账号", Modifier.weight(1f).semantics { liveRegion = LiveRegionMode.Polite })
            TextButton({ search(""); show(PreviewFilter.ALL) }, enabled = idle) { Text("清空筛选") }
        }
    } else {
        LazyColumn(Modifier.fillMaxWidth().heightIn(max = 320.dp), state = list,
            verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(results, key = { it.index }) { item ->
                val selected = item.selectable && item.index in checked
                PreviewRow(item, config, selected, idle) { enabled ->
                    focus.clearFocus()
                    checked = if (enabled) checked + item.index else checked - item.index
                }
            }
        }
    }
    val hidden = chosen.size - results.count { it.selectable && it.index in checked }
    PreviewSummary(chosen, hidden, config, pendingExtras)
    FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End)) {
        TextButton(cancel, enabled = idle) { Text("取消导入") }
        Button({
            focus.clearFocus()
            // Keep the file's order even after searching or toggling individual rows.
            confirm(chosen.map { it.index })
        }, enabled = idle && chosen.isNotEmpty()) { Text(if (config) "确认合并" else "确认追加") }
    }
}

@Composable private fun PreviewRow(item: PreviewAccount, config: Boolean, selected: Boolean,
    idle: Boolean, onChecked: (Boolean) -> Unit) {
    val enabled = idle && item.selectable
    Surface(shape = MaterialTheme.shapes.large,
        color = if (selected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh) {
        Row(Modifier.fillMaxWidth().toggleable(selected, enabled = enabled, role = Role.Checkbox, onValueChange = onChecked)
            .padding(12.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Checkbox(selected, onCheckedChange = null, enabled = enabled)
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Text(item.name, style = MaterialTheme.typography.titleSmall)
                Text("${item.operation} · ${item.kind}", style = MaterialTheme.typography.labelLarge,
                    color = if (item.selectable) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.error)
                if (item.previousName.isNotEmpty() && item.previousName != item.name) {
                    Text("原名称 · ${item.previousName}", style = MaterialTheme.typography.bodySmall)
                }
                if (item.model.isNotEmpty()) Text(item.model, style = MaterialTheme.typography.bodySmall)
                if (!config) Text("${item.chats} 个对话 · ${item.turns} 轮问答", style = MaterialTheme.typography.bodySmall)
                if (item.flags.isNotEmpty()) Text(item.flags, style = MaterialTheme.typography.labelMedium)
                if (item.hasProxy) Text(item.proxy, style = MaterialTheme.typography.bodySmall)
                if (item.problem.isNotEmpty()) Text(item.problem, style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error)
            }
        }
    }
}

@Composable private fun PreviewSummary(chosen: List<PreviewAccount>, hidden: Int, config: Boolean, pendingExtras: Boolean) {
    val duplicates = chosen.count { it.action == "rename" }
    val merges = chosen.count { it.action == "merge" }
    val proxies = chosen.count { it.hasProxy }
    val prompts = chosen.count { it.hasPrompt }
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.secondaryContainer) {
        Column(Modifier.fillMaxWidth().padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            val counts = when {
                !config -> "${chosen.sumOf { it.chats }} 个对话"
                chosen.isEmpty() -> "请选择要合并的账号"
                chosen.all { it.action == "same" } -> "配置无变化"
                else -> "新增 ${chosen.count { it.action == "add" }} · 更新 $merges"
            }
            Text("已选 ${chosen.size} 个账号 · $counts",
                Modifier.semantics { liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.titleMedium)
            if (hidden > 0) Text("其中 $hidden 个已选账号未显示，确认后也会导入。", style = MaterialTheme.typography.bodySmall)
            if (duplicates > 0) Text("$duplicates 个账号可能重名，按文件顺序追加，重名时自动加序号。", style = MaterialTheme.typography.bodySmall)
            if (proxies > 0) Text("$proxies 个账号带有代理地址。连接会经过代理，请确认其可信。", style = MaterialTheme.typography.bodySmall)
            if (prompts > 0) Text("$prompts 个账号含系统提示词。请在使用前核对内容，避免影响回复。", style = MaterialTheme.typography.bodySmall)
            if (pendingExtras && !config) Text("追加后会打开恢复的账号，未发送的附件和本次选择的工具会清空。",
                style = MaterialTheme.typography.bodySmall)
        }
    }
}
