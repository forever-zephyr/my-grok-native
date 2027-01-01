package dev.mygrok.nativeapp

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject

internal val Client.hasPendingExtras get() = files.isNotEmpty() || tools.isNotEmpty()

@Composable internal fun SwitchWarning(name: String, cancel: () -> Unit, proceed: () -> Unit) {
    AlertDialog(onDismissRequest = cancel, title = { Text("切换到「$name」？") },
        text = { Text("文字草稿会保留。未发送的附件和本次选择的工具会清空。") },
        confirmButton = { TextButton(proceed) { Text("继续切换") } },
        dismissButton = { TextButton(cancel) { Text("取消") } })
}

private enum class AccountFilter(val label: String) {
    ALL("全部"), SETUP("待设置"), USABLE("可使用")
}

// 官网可直接手动记录，是否能使用与 API 的 ready 标记无关。
internal fun JSONObject.accountSetupReason(): String? = when {
    optBoolean("web") || optBoolean("local") || optBoolean("ready") -> null
    !optBoolean("chatgpt") -> "待填 API Key"
    optBoolean("signedIn") -> "待授权套餐"
    else -> "待登录"
}

private class AccountItem(val profile: JSONObject) {
    val group = profile.optString("group")
    val setup = profile.accountSetupReason()
    val status = setup ?: when {
        profile.optBoolean("web") -> "官网 · 手动记录"
        profile.optBoolean("local") -> "本地模型"
        else -> "已配置"
    }
    val details = when {
        profile.optBoolean("web") -> ""
        profile.optBoolean("local") -> profile.optString("model")
        profile.optBoolean("chatgpt") -> listOf(profile.optString("route").ifBlank { "ChatGPT" }, profile.optString("model"))
            .filter(String::isNotBlank).joinToString(" · ")
        else -> listOf("Grok API", profile.optString("route"), profile.optString("model"))
            .filter(String::isNotBlank).joinToString(" · ")
    }
    val labels = listOf(group, profile.optString("tags"), profile.optString("note"))
        .filter(String::isNotBlank).joinToString(" · ")

    fun matches(word: String) = profile.matchesAccount(word) || status.contains(word, true) || details.contains(word, true)
}

@OptIn(ExperimentalLayoutApi::class)
@Composable internal fun AccountList(vm: Client, idle: Boolean) {
    var query by rememberSaveable { mutableStateOf("") }
    var group by rememberSaveable { mutableStateOf("") }
    var filter by rememberSaveable { mutableStateOf(AccountFilter.ALL) }
    var pending by remember { mutableStateOf<JSONObject?>(null) }
    val focus = LocalFocusManager.current
    val accounts = remember(vm.state) { vm.accounts.map(::AccountItem) }
    val groups = remember(accounts) { accounts.map { it.group }.filter(String::isNotBlank).distinct() }
    val activeGroup = group.takeIf { it in groups }.orEmpty()
    var limit by rememberSaveable(query, activeGroup, filter) { mutableIntStateOf(12) }
    val sorted = remember(accounts) {
        accounts.sortedWith(compareByDescending<AccountItem> { it.profile.optBoolean("pinned") }
            .thenByDescending { it.profile.optLong("recent") })
    }
    val candidates = remember(sorted, query, activeGroup) {
        val words = query.trim().split(Regex("\\s+")).filter(String::isNotEmpty)
        sorted.filter { item -> (activeGroup.isEmpty() || item.group == activeGroup) && words.all(item::matches) }
    }
    val setupCount = remember(candidates) { candidates.count { it.setup != null } }
    val matches = remember(candidates, filter) {
        when (filter) {
            AccountFilter.ALL -> candidates
            AccountFilter.SETUP -> candidates.filter { it.setup != null }
            AccountFilter.USABLE -> candidates.filter { it.setup == null }
        }
    }
    fun clearFilters() {
        query = ""
        group = ""
        filter = AccountFilter.ALL
        focus.clearFocus()
    }
    Row(Modifier.horizontalScroll(rememberScrollState())) {
        TextButton({ vm.panel = "batchImport" }, enabled = idle) { Text("批量导入") }
        if (accounts.isNotEmpty()) TextButton({ vm.panel = "batchProxy" }, enabled = idle) { Text("批量代理") }
        if (accounts.isNotEmpty()) TextButton({ vm.panel = "globalSearch" }, enabled = idle) { Text("全局搜索") }
    }
    if (accounts.size > 1 || query.isNotEmpty()) {
        OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), singleLine = true,
            label = { Text("搜索账号、分组、备注、模型或连接方式", maxLines = 1, overflow = TextOverflow.Ellipsis) },
            enabled = idle, keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
            keyboardActions = KeyboardActions(onSearch = { focus.clearFocus() }),
            trailingIcon = { if (query.isNotEmpty()) TextButton({ query = "" }, enabled = idle) { Text("清除") } })
    }
    if (groups.isNotEmpty()) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        FilterChip(activeGroup.isEmpty(), { group = "" }, { Text("全部分组") }, enabled = idle)
        Row(Modifier.weight(1f).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            groups.forEach { name ->
                FilterChip(activeGroup == name, { group = name }, {
                    Text(name, Modifier.widthIn(max = 160.dp), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }, enabled = idle)
            }
        }
    }
    if (accounts.isNotEmpty()) FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        AccountFilter.entries.forEach { option ->
            val count = when (option) {
                AccountFilter.ALL -> candidates.size
                AccountFilter.SETUP -> setupCount
                AccountFilter.USABLE -> candidates.size - setupCount
            }
            FilterChip(filter == option, { filter = option; focus.clearFocus() },
                { Text("${option.label} $count") }, enabled = idle)
        }
    }
    fun activate(p: JSONObject) = vm.execute(command("activate", p.getString("id")))
    if (accounts.isNotEmpty() && matches.isEmpty()) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text("没有匹配的账号", Modifier.weight(1f).semantics { liveRegion = LiveRegionMode.Polite })
            TextButton(::clearFilters, enabled = idle) { Text("清空筛选") }
        }
    }
    for (item in matches.take(limit)) {
        val p = item.profile
        val current = p.getString("id") == vm.owner
        val draft = if (current && vm.chat.isEmpty()) (vm.draft.isNotEmpty() || vm.manualAnswer.isNotEmpty()) else p.optBoolean("hasDraft")
        Surface(onClick = {
            if (current) vm.panel = ""
            else if (vm.hasPendingExtras) pending = p
            else activate(p)
        }, modifier = Modifier.semantics { selected = current }, enabled = idle, shape = MaterialTheme.shapes.large,
            color = if (current) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh) {
            Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
                verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Text((if (p.optBoolean("pinned")) "★ " else "") + (if (current) "当前 · " else "") + p.getString("name"),
                    style = MaterialTheme.typography.titleMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
                if (item.labels.isNotEmpty()) Text(item.labels, maxLines = 2, overflow = TextOverflow.Ellipsis,
                    style = MaterialTheme.typography.bodySmall)
                if (item.details.isNotEmpty()) Text(item.details, maxLines = 2, overflow = TextOverflow.Ellipsis,
                    style = MaterialTheme.typography.bodySmall)
                if (draft) Text("新对话有草稿", style = MaterialTheme.typography.labelMedium)
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text(item.status, Modifier.weight(1f), style = MaterialTheme.typography.labelLarge,
                        color = if (item.setup != null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary)
                    TextButton({ vm.editing = p; vm.panel = "labels" }, enabled = idle) { Text("整理") }
                    TextButton({ when {
                        p.optBoolean("web") -> vm.editWeb(p)
                        p.optBoolean("chatgpt") -> vm.editGPT(p)
                        p.optBoolean("local") -> vm.editLocal(p)
                        else -> vm.edit(p)
                    } }, enabled = idle) { Text("编辑") }
                }
            }
        }
    }
    if (matches.size > limit) TextButton({ limit += 12 }, enabled = idle) { Text("显示更多账号（还剩 ${matches.size - limit}）") }
    Button({ vm.edit(null) }, enabled = idle) { Text("添加账号") }
    WebEntry(vm, idle)
    LocalEntry(vm, idle)
    ChatGPTEntry(vm, idle)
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
        vm.execute(settings("probe"), onPreview = { check = it })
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
        TextButton(vm::closeAccountEditor, enabled = idle) { Text("取消") }
    }
    if (confirm) SwitchWarning(name, { confirm = false }) { confirm = false; save() }
    if (p != null) Row {
        if (saved) TextButton({ vm.panel = "logout" }, enabled = idle) { Text("退出账号") }
        TextButton({ vm.panel = "deleteAccount" }, enabled = idle) { Text("删除账号") }
    }
}

@Composable internal fun ChatGPTEntry(vm: Client, idle: Boolean) {
    FilledTonalButton({ vm.editGPT() }, enabled = idle) { Text("Continue with ChatGPT") }
}

@Composable internal fun ChatGPTEditor(vm: Client, idle: Boolean) {
    val p = vm.editing
    var name by remember(p) { mutableStateOf(p?.getString("name") ?: generateSequence(1) { it + 1 }
        .map { if (it == 1) "ChatGPT" else "ChatGPT $it" }
        .first { candidate -> vm.accounts.none { it.getString("name") == candidate } }) }
    var proxy by remember(p) { mutableStateOf(p?.getString("proxy").orEmpty()) }
    var auth by remember(p) { mutableStateOf("") }
    var clear by remember(p) { mutableStateOf(false) }
    var warn by remember { mutableStateOf(false) }
    var copyOnly by remember { mutableStateOf(false) }
    val focus = LocalFocusManager.current
    fun login() {
        focus.clearFocus()
        val cmd = command("loginGPT", p?.getString("id").orEmpty()).put("name", name)
            .put("proxy", proxy).put("auth", auth).put("clearAuth", clear).put("consent", true)
        if (p != null) cmd.put("returnOwner", vm.owner).put("chat", vm.chat)
        vm.execute(cmd, copyLogin = copyOnly)
    }
    fun start(copy: Boolean) {
        copyOnly = copy
        if (p == null && vm.hasPendingExtras) warn = true else login()
    }
    if (vm.busy == "loginGPT") {
        LoginWait(vm, name)
        return
    }
    Text("ChatGPT", style = MaterialTheme.typography.headlineSmall)
    Text("可打开默认浏览器，或复制链接到本机其他浏览器授权。发送文字会使用所选 ChatGPT 套餐额度，可能消耗点数。对话保存在本机，不同步官网历史。")
    OutlinedTextField(name, { name = it }, Modifier.fillMaxWidth(), singleLine = true,
        label = { Text("显示名称") })
    OutlinedTextField(proxy, { if (it != proxy) { proxy = it; auth = ""; clear = false } }, Modifier.fillMaxWidth(), singleLine = true,
        label = { Text("代理地址（可选）") }, placeholder = { Text("socks5h://主机:端口") },
        supportingText = { Text("支持 HTTP 或 SOCKS5H。浏览器使用系统网络，应用在授权成功后保存设置。") })
    if (proxy.isNotBlank()) {
        OutlinedTextField(auth, { auth = it }, Modifier.fillMaxWidth(), singleLine = true, enabled = !clear,
            label = { Text("代理用户名:密码（可选）") }, visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
            supportingText = { Text("仅使用可信代理。地址相同时留空沿用已保存的认证。") })
        if (p?.optBoolean("signedIn") == true) FilterChip(clear, { clear = !clear; auth = "" }, { Text("清除代理认证") })
    }
    Button({ start(false) }, enabled = idle && name.isNotBlank()) { Text("Continue with ChatGPT") }
    OutlinedButton({ start(true) }, enabled = idle && name.isNotBlank()) { Text("复制授权链接") }
    TextButton(vm::managePlan, enabled = idle) { Text("管理套餐用量 ↗") }
    Row {
        if (p?.optBoolean("signedIn") == true) TextButton({ vm.panel = "logout" }, enabled = idle) { Text("退出账号") }
        if (p != null) TextButton({ vm.panel = "deleteAccount" }, enabled = idle) { Text("删除账号与对话") }
        TextButton(vm::closeAccountEditor, enabled = idle) { Text("取消") }
    }
    if (warn) SwitchWarning(name, { warn = false }) { warn = false; login() }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable private fun LoginWait(vm: Client, name: String) {
    val copies = vm.loginCopies
    val ready = vm.canCopyLoginLink
    Text("等待 ChatGPT 授权", style = MaterialTheme.typography.headlineSmall)
    Text(name, maxLines = 1, overflow = TextOverflow.Ellipsis,
        style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
    FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End)) {
        TextButton(vm::cancel) { Text("取消登录") }
        FilledTonalButton(vm::copyLoginLink, enabled = ready) {
            Text(if (copies > 0) "重新复制链接" else "复制授权链接")
        }
    }
    LinearProgressIndicator(Modifier.fillMaxWidth())
    Text(when {
        !ready -> "正在准备登录…"
        copies == 0 -> "请在浏览器完成授权。也可以复制链接，换用本机的其他浏览器。"
        copies == 1 -> "已复制授权链接，请粘贴到本机浏览器。"
        else -> "已重新复制同一链接（第 ${copies} 次）。"
    }, Modifier.semantics { liveRegion = LiveRegionMode.Polite })
    Text("请在五分钟内完成授权，再返回这里。重新复制不会延长有效期，请勿转发链接。",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}
