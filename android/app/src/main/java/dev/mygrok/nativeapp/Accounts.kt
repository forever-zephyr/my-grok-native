package dev.mygrok.nativeapp

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import org.json.JSONObject

internal val Client.hasPendingExtras get() = files.isNotEmpty() || tools.isNotEmpty()

@Composable internal fun SwitchWarning(name: String, cancel: () -> Unit, proceed: () -> Unit) {
    AlertDialog(onDismissRequest = cancel, title = { Text("切换到「$name」？") },
        text = { Text("文字草稿会保留。未发送的附件和本次选择的工具会清空。") },
        confirmButton = { TextButton(proceed) { Text("继续切换") } },
        dismissButton = { TextButton(cancel) { Text("取消") } })
}

@Composable internal fun AccountList(vm: Client, idle: Boolean) {
    var query by remember { mutableStateOf("") }
    var pending by remember { mutableStateOf<JSONObject?>(null) }
    var limit by remember(query) { mutableIntStateOf(12) }
    val accounts = remember(vm.state) { vm.accounts }
    val matches = remember(accounts, query) {
        val term = query.trim()
        accounts.filter { p -> listOf("name", "model", "route").any { p.getString(it).contains(term, true) } }
            .sortedByDescending { it.getString("id") == vm.owner }
    }
    if (accounts.size > 1) {
        OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), singleLine = true,
            label = { Text("搜索账号、模型或连接方式") }, enabled = idle,
            trailingIcon = { if (query.isNotEmpty()) TextButton({ query = "" }) { Text("清除") } })
    }
    fun activate(p: JSONObject) = vm.execute(command("activate", p.getString("id")))
    if (accounts.isNotEmpty() && matches.isEmpty()) Text("没有匹配的账号")
    for (p in matches.take(limit)) {
        val selected = p.getString("id") == vm.owner
        val draft = if (selected && vm.chat.isEmpty()) vm.draft.isNotEmpty() else p.optBoolean("hasDraft")
        val details = if (p.optBoolean("web")) listOfNotNull("官网 · 手动记录", if (draft) "新对话有草稿" else null)
            else listOfNotNull(p.getString("route"), p.getString("model"),
            if (!p.getBoolean("ready")) "待填 API Key" else null, if (draft) "新对话有草稿" else null)
        Surface(onClick = {
            if (selected) vm.panel = ""
            else if (vm.hasPendingExtras) pending = p
            else activate(p)
        }, enabled = idle, shape = MaterialTheme.shapes.large,
            color = if (selected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh) {
            Row(Modifier.fillMaxWidth().padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text((if (selected) "当前 · " else "") + p.getString("name"),
                        style = MaterialTheme.typography.titleMedium)
                    Text(details.joinToString(" · "), style = MaterialTheme.typography.bodySmall)
                }
                TextButton({ when {
                    p.optBoolean("web") -> vm.editWeb(p)
                    p.optBoolean("local") -> vm.editLocal(p)
                    else -> vm.edit(p)
                } }, enabled = idle) { Text("编辑") }
            }
        }
    }
    if (matches.size > limit) TextButton({ limit += 12 }) { Text("显示更多账号（还剩 ${matches.size - limit}）") }
    Button({ vm.edit(null) }, enabled = idle) { Text("添加账号") }
    WebEntry(vm, idle)
    LocalEntry(vm, idle)
    pending?.let { p ->
        SwitchWarning(p.getString("name"), { pending = null }) { pending = null; activate(p) }
    }
}

@Composable internal fun Editor(vm: Client, idle: Boolean) {
    val p = vm.editing
    val saved = p?.optBoolean("ready") == true
    var name by remember { mutableStateOf(p?.getString("name").orEmpty()) }
    var model by remember { mutableStateOf(p?.getString("model") ?: "grok-4.7") }
    var proxy by remember { mutableStateOf(p?.getString("proxy").orEmpty()) }
    var key by remember { mutableStateOf("") }
    var auth by remember { mutableStateOf("") }
    var clear by remember { mutableStateOf(false) }
    var check by remember { mutableStateOf<JSONObject?>(null) }
    var confirm by remember { mutableStateOf(false) }
    val full = Modifier.fillMaxWidth()
    fun changeProxy(value: String) {
        if (value == proxy) return
        proxy = value
        auth = ""
        clear = false
        check = null
    }
    fun settings(op: String) = command(op, p?.getString("id").orEmpty())
        .put("proxy", proxy).put("key", key).put("auth", auth).put("clearAuth", clear)
    fun save() {
        val cmd = settings("save").put("name", name).put("model", model)
        if (p != null) cmd.put("returnOwner", vm.owner).put("chat", vm.chat)
        vm.execute(cmd)
    }
    Text(if (p == null) "添加账号" else "账号设置", style = MaterialTheme.typography.headlineSmall)
    OutlinedTextField(name, { name = it }, full, enabled = idle, label = { Text("账号名称") }, singleLine = true)
    OutlinedTextField(key, { key = it; check = null }, full, enabled = idle,
        label = { Text(if (saved) "API Key（留空保留）" else "API Key") }, singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password), visualTransformation = PasswordVisualTransformation())
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for ((prefix, label) in listOf("" to "直连", "http://" to "HTTP", "socks5h://" to "SOCKS5")) {
            FilterChip(if (prefix.isEmpty()) proxy.isBlank() else proxy.startsWith(prefix),
                { changeProxy(if (prefix.isEmpty()) "" else prefix + proxy.trim().substringAfter("://")) },
                { Text(label) }, enabled = idle)
        }
    }
    OutlinedTextField(proxy, { changeProxy(it) }, full, enabled = idle, label = { Text("代理（留空直连）") },
        singleLine = true, supportingText = { Text("http://主机:端口 或 socks5h://主机:端口") })
    if (proxy.isNotBlank()) {
        OutlinedTextField(auth, { auth = it; clear = false; check = null }, full, enabled = idle,
            label = { Text("代理认证 · 用户名:密码（可选）") },
            supportingText = { Text("仅同一代理可沿用已保存认证。变更地址后请重新填写。仅使用可信代理，认证可能明文传输。") },
            singleLine = true, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
            visualTransformation = PasswordVisualTransformation())
        if (saved && auth.isEmpty() && proxy.trim() == p?.optString("proxy")) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Checkbox(clear, { clear = it; check = null }, enabled = idle)
                Text("清除原代理认证")
            }
        }
    }
    OutlinedTextField(model, { model = it }, full, enabled = idle, label = { Text("新对话的模型 ID") }, singleLine = true)
    Text("测试用当前填写的设置请求官方模型列表，不发消息，不保存更改。", style = MaterialTheme.typography.bodySmall)
    if (vm.busy == "probe") TextButton(vm::cancel) { Text("停止测试") }
    else FilledTonalButton({
        check = null
        vm.execute(settings("probe"), onProbe = { check = it })
    }, enabled = idle && (saved || key.isNotBlank())) { Text("测试连接并获取模型") }
    check?.let { result ->
        val ids = result.getJSONArray("models")
        Text("${result.getString("route")} · 模型列表可访问 · ${result.getLong("elapsedMs")} ms · ${ids.length()} 个模型",
            color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
        LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            items(ids.length()) { i ->
                val id = ids.getString(i)
                FilterChip(id == model, { model = id }, { Text(id) }, enabled = idle)
            }
        }
    }
    Row {
        Button({ if (p == null && vm.hasPendingExtras) confirm = true else save() },
            enabled = idle && name.isNotBlank() && model.isNotBlank() && (key.isNotBlank() || saved)) { Text("保存账号") }
        TextButton({ vm.panel = "" }, enabled = idle) { Text("取消") }
    }
    if (confirm) SwitchWarning(name, { confirm = false }) { confirm = false; save() }
    if (p != null) Row {
        if (saved) TextButton({ vm.panel = "logout" }, enabled = idle) { Text("退出账号") }
        TextButton({ vm.panel = "deleteAccount" }, enabled = idle) { Text("删除账号") }
    }
}
