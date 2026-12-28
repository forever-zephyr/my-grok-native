package dev.mygrok.nativeapp

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.OpenDocument
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import java.io.ByteArrayOutputStream
import java.io.InputStream
import org.json.JSONArray
import org.json.JSONObject

internal fun Client.directoryCommand(op: String) =
    command(op, owner, chat).put("before", state.optString("before"))

private fun JSONObject.isApi() = !optBoolean("web") && !optBoolean("local") && !optBoolean("chatgpt")

@Composable internal fun LabelEditor(vm: Client, idle: Boolean) {
    val profile = vm.editing ?: return
    var group by remember(profile) { mutableStateOf(profile.optString("group")) }
    var tags by remember(profile) { mutableStateOf(profile.optString("tags")) }
    var note by remember(profile) { mutableStateOf(profile.optString("note")) }
    var pinned by remember(profile) { mutableStateOf(profile.optBoolean("pinned")) }
    Text(profile.getString("name"), style = MaterialTheme.typography.headlineSmall)
    Text("仅在本机保存。可按分组、标签和备注搜索，请勿填写凭据。")
    OutlinedTextField(group, { group = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("分组") })
    val groups = remember(vm.state) { vm.accounts.map { it.optString("group") }.filter { it.isNotEmpty() }.distinct() }
    if (groups.isNotEmpty()) Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        groups.forEach { FilterChip(group == it, { group = it }, { Text(it) }, enabled = idle) }
    }
    OutlinedTextField(tags, { tags = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("标签") }, placeholder = { Text("工作、备用") })
    OutlinedTextField(note, { note = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("备注") })
    Row(verticalAlignment = Alignment.CenterVertically) {
        Checkbox(pinned, { pinned = it }, enabled = idle)
        Text("置顶账号")
    }
    Row {
        Button({ vm.execute(vm.directoryCommand("labels").put("id", profile.getString("id"))
            .put("group", group).put("tags", tags).put("note", note).put("pinned", pinned)) },
            enabled = idle) { Text("保存整理") }
        TextButton({ vm.panel = "accounts" }, enabled = idle) { Text("返回账号") }
    }
}

@Composable internal fun BatchProxy(vm: Client, idle: Boolean) {
    val apis = remember(vm.state) { vm.accounts.filter { it.isApi() } }
    var selected by remember { mutableStateOf(emptySet<String>()) }
    var proxy by remember { mutableStateOf("") }
    var preview by remember { mutableStateOf<JSONObject?>(null) }
    var filter by remember { mutableStateOf("") }
    val matches = remember(apis, filter) {
        val term = filter.trim()
        if (term.isEmpty()) apis else apis.filter { it.matchesAccount(term) }
    }
    fun request(op: String) = vm.directoryCommand(op).put("ids", JSONArray(selected.toList())).put("proxy", proxy)
    Text("批量代理 · 已选 ${selected.size}", style = MaterialTheme.typography.headlineSmall)
    Text("仅限 Grok API 账号。地址变更会清除对应的代理认证，原 API Key 保留。")
    OutlinedTextField(proxy, { proxy = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("代理地址（留空直连）") }, supportingText = { Text("http://主机:端口 或 socks5h://主机:端口") })
    Row {
        Button({ vm.execute(request("previewProxy"), onPreview = { preview = it }) },
            enabled = idle && selected.isNotEmpty()) { Text("核对更改") }
        TextButton({ vm.panel = "accounts" }, enabled = idle) { Text("返回账号") }
    }
    if (apis.isEmpty()) Text("没有可修改的 API 账号")
    else {
        OutlinedTextField(filter, { filter = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
            label = { Text("筛选账号或分组") })
        Row {
            TextButton({ selected = selected + matches.map { it.getString("id") } },
                enabled = idle && matches.isNotEmpty()) { Text("选中筛选结果") }
            TextButton({ selected = emptySet() }, enabled = idle) { Text("清空选择") }
        }
    }
    if (apis.isNotEmpty() && matches.isEmpty()) Text("没有匹配的 API 账号")
    val surface = MaterialTheme.colorScheme.surfaceContainerHigh
    val shape = MaterialTheme.shapes.medium
    val small = MaterialTheme.typography.bodySmall
    LazyColumn(Modifier.fillMaxWidth().heightIn(max = 360.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        items(matches, key = { it.getString("id") }, contentType = { "proxy" }) { p ->
            val id = p.getString("id")
            Surface(onClick = { selected = if (id in selected) selected - id else selected + id },
                enabled = idle, shape = shape, color = surface) {
                Row(Modifier.fillMaxWidth().padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                    Checkbox(id in selected, null)
                    Column(Modifier.padding(start = 10.dp)) {
                        Text(p.getString("name"))
                        Text(p.optString("proxy").ifBlank { "直连" }, style = small)
                    }
                }
            }
        }
    }
    preview?.let { report ->
        val changed = report.getInt("changed")
        val target = report.getString("proxy").ifEmpty { "直连" }
        val rows = remember(report) { report.getJSONArray("items").rows() }
        AlertDialog(onDismissRequest = { preview = null },
            title = { Text(if (changed == 0) "代理地址未变化" else "修改 ${changed} 个账号的代理？") },
            text = { Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("目标 · $target")
                Text("地址不变 ${report.getInt("unchanged")} 个。仅变更地址的账号需重新填写代理认证。")
                LazyColumn(Modifier.fillMaxWidth().heightIn(max = 240.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    items(rows, key = { it.getString("id") }, contentType = { "route" }) { row ->
                        val old = row.getString("from").ifEmpty { "直连" }
                        Text(row.getString("name") + " · " + old + if (row.getBoolean("change")) " → $target" else " · 不变")
                    }
                }
            } },
            confirmButton = { Button({
                preview = null
                vm.execute(request("batchProxy").put("confirmed", true).put("preview", report))
            }, enabled = idle && changed > 0) { Text("确认修改") } },
            dismissButton = { TextButton({ preview = null }) { Text("取消") } })
    }
}

internal fun readAccountList(input: InputStream): String {
    val bytes = ByteArrayOutputStream()
    val block = ByteArray(8192)
    while (true) {
        val n = input.read(block)
        if (n < 0) break
        require(n > 0 && bytes.size() + n <= 512 * 1024)
        bytes.write(block, 0, n)
    }
    return bytes.toByteArray().decodeToString(throwOnInvalidSequence = true)
}

@Composable internal fun BatchImport(vm: Client, idle: Boolean) {
    var text by remember { mutableStateOf("") }
    var preview by remember { mutableStateOf<JSONObject?>(null) }
    var fileText by remember { mutableStateOf<String?>(null) }
    val picker = rememberLauncherForActivityResult(OpenDocument()) { uri ->
        if (uri != null) {
            val cmd = command("previewAccounts")
            preview = null
            fileText = null
            vm.execute(cmd, uri, onPreview = {
                fileText = cmd.getString("text")
                preview = it
            })
        }
    }
    Text("批量导入账号", style = MaterialTheme.typography.headlineSmall)
    Text("粘贴 CSV 或 JSON 数组。type 可填 web、api、local，默认 web。重名跳过，不覆盖已有账号。请勿粘贴凭据。")
    Text("name,type,model,proxy,group,tags,note", style = MaterialTheme.typography.bodySmall)
    TextButton({ picker.launch(arrayOf("*/*")) }, enabled = idle) { Text("选择 CSV 或 JSON 文件") }
    if (fileText != null) {
        Text("正在预览文件内容 · UTF-8")
        TextButton({ fileText = null; preview = null }, enabled = idle) { Text("返回粘贴") }
    } else OutlinedTextField(text, { text = it; preview = null }, Modifier.fillMaxWidth(), minLines = 3, maxLines = 7,
        enabled = idle, label = { Text("账号清单") }, placeholder = { Text("name,type,group\n个人,web,日常") })
    Row {
        if (fileText == null) Button({ vm.execute(command("previewAccounts").put("text", text), onPreview = { preview = it }) },
            enabled = idle && text.isNotBlank()) { Text("预览清单") }
        TextButton({ vm.panel = "accounts" }, enabled = idle) { Text("返回账号") }
    }
    preview?.let { report ->
        Text("新增 ${report.getInt("added")} 个 · 跳过重名 ${report.getInt("skipped")} 个")
        val previewItems = report.getJSONArray("items")
        Button({ vm.execute(vm.directoryCommand("addAccounts").put("text", fileText ?: text).put("preview", previewItems)) },
            enabled = idle && report.getInt("added") > 0) { Text("确认新增") }
        val entries = remember(previewItems) { previewItems.rows() }
        LazyColumn(Modifier.fillMaxWidth().heightIn(max = 360.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(entries, key = { it.getString("location") }, contentType = { "preview" }) { p ->
                val status = if (p.getBoolean("skip")) p.getString("reason") + "，跳过" else "新增"
                Text(listOf(p.getString("location"), status, p.getString("name"), p.getString("type"), p.getString("model"),
                    p.getString("group"), p.getString("proxy"), p.getString("tags"), p.getString("note"))
                    .filter(String::isNotEmpty).joinToString(" · "))
            }
        }
    }
}

internal fun JSONObject.matchesAccount(term: String) =
    listOf("name", "model", "route", "group", "tags", "note").any { optString(it).contains(term, true) }

@Composable internal fun GlobalSearch(vm: Client, idle: Boolean) {
    val result = vm.messageIndex
    var query by remember { mutableStateOf(result.optString("query")) }
    var pending by remember { mutableStateOf<JSONObject?>(null) }
    fun search(page: Int) = vm.execute(command("globalSearch").put("query", query).put("page", page))
    fun open(row: JSONObject) = vm.execute(command("openResult", row.getString("owner"), row.getString("chat"))
        .put("turn", row.getString("turn")).put("side", row.getString("side")))
    Text("全局搜索", style = MaterialTheme.typography.headlineSmall)
    Text("搜索本机所有账号和文件夹。每个对话显示最近的匹配，点击可切换账号并定位。")
    OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("标题、提问或回复") })
    Row {
        if (vm.busy == "globalSearch") Button(vm::cancel) { Text("停止搜索") }
        else Button({ search(0) }, enabled = idle && query.isNotBlank()) { Text("搜索全部账号") }
        TextButton({ vm.panel = "history" }, enabled = idle) { Text("返回历史") }
    }
    if (!result.has("query") || result.optString("query") != query.trim()) return
    val rows = remember(result) { result.getJSONArray("items").rows() }
    val page = result.getInt("page")
    if (rows.isEmpty()) Text("没有匹配的本地对话")
    if (page > 0 || result.getBoolean("more")) Row(verticalAlignment = Alignment.CenterVertically) {
        TextButton({ search(page - 1) }, enabled = idle && page > 0) { Text("上一页") }
        Text("第 ${page + 1} 页")
        TextButton({ search(page + 1) }, enabled = idle && result.getBoolean("more")) { Text("下一页") }
    }
    for (row in rows) {
        Surface(onClick = {
            if (vm.hasPendingExtras && (vm.owner != row.getString("owner") || vm.chat != row.getString("chat"))) pending = row
            else open(row)
        }, enabled = idle, shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainerHigh) {
            Column(Modifier.fillMaxWidth().padding(12.dp)) {
                Text(row.getString("name") + " · " + row.getString("title"), maxLines = 2,
                    overflow = TextOverflow.Ellipsis, color = MaterialTheme.colorScheme.primary)
                val prefix = when (row.getString("side")) { "q" -> "提问 · "; "a" -> "回复 · "; else -> "标题匹配" }
                Text(prefix + row.getString("preview"), maxLines = 3, overflow = TextOverflow.Ellipsis)
            }
        }
    }
    pending?.let { row -> SwitchWarning(row.getString("name"), { pending = null }) { pending = null; open(row) } }
}
