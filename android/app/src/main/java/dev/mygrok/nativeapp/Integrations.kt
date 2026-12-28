package dev.mygrok.nativeapp

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp

@Composable internal fun LocalEntry(vm: Client, idle: Boolean) {
    FilledTonalButton({ vm.editLocal() }, enabled = idle) { Text("本机模型 · llama.cpp") }
}

@Composable internal fun LocalEditor(vm: Client, idle: Boolean) {
    val p = vm.editing
    var name by remember(p) { mutableStateOf(p?.getString("name") ?: "本机模型") }
    var model by remember(p) { mutableStateOf(p?.getString("model") ?: "local") }
    var warn by remember { mutableStateOf(false) }
    fun save() {
        val cmd = command("saveLocal", p?.getString("id").orEmpty()).put("name", name).put("model", model)
        if (p != null) cmd.put("returnOwner", vm.owner).put("chat", vm.chat)
        vm.execute(cmd)
    }
    Text("本机模型", style = MaterialTheme.typography.headlineSmall)
    Text("请先在这台设备上启动可信的 llama-server，监听 127.0.0.1:8080。应用不包含模型或推理服务。")
    Text("发送时，提问、所选历史和已启用的提示词会交给该端口上的服务。只支持文本，不使用密钥或代理。", style = MaterialTheme.typography.bodySmall)
    OutlinedTextField(name, { name = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("显示名称") })
    OutlinedTextField(model, { model = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("模型别名") }, supportingText = { Text("对应 llama-server 的 --alias。保存后可点顶部模型名刷新列表。") })
    Row {
        Button({ if (p == null && vm.hasPendingExtras) warn = true else save() },
            enabled = idle && name.isNotBlank() && model.isNotBlank()) { Text("保存本机模型") }
        TextButton({ vm.panel = "" }, enabled = idle) { Text("取消") }
    }
    if (p != null) TextButton({ vm.panel = "deleteAccount" }, enabled = idle) { Text("删除配置与对话") }
    if (warn) SwitchWarning(name, { warn = false }) { warn = false; save() }
}

@Composable internal fun WebShortcut(vm: Client, idle: Boolean) {
    val saved = vm.state.optString("webLink")
    var link by remember(vm.chat, saved) { mutableStateOf(saved) }
    OutlinedTextField(link, { link = it }, Modifier.fillMaxWidth(), singleLine = true, enabled = idle,
        label = { Text("官网对话链接") }, supportingText = { Text("从浏览器复制 https://grok.com/c/ 开头的对话地址。仅保存在本机，不随备份导出。") })
    fun save(value: String) = vm.execute(command("linkWeb", vm.owner, vm.chat).put("link", value))
    Row {
        FilledTonalButton({ save(link) }, enabled = idle && link.isNotBlank() && link != saved) { Text("保存快捷入口") }
        if (saved.isNotEmpty()) TextButton({ save("") }, enabled = idle) { Text("移除入口") }
    }
}

@Composable internal fun IncomingText(vm: Client, idle: Boolean) {
    val text = vm.incoming
    Text("分享预览", style = MaterialTheme.typography.headlineSmall)
    SelectionContainer { Text(text.take(600) + if (text.length > 600) "…" else "") }
    val account = vm.current
    Text(if (account == null) "请先选择使用方式，分享内容会暂留在内存中。"
         else "将内容追加到「${account.getString("name")}」的「${vm.state.optString("title").ifBlank { "新对话" }}」。不会自动发送。",
         style = MaterialTheme.typography.bodySmall)
    fun insert(reply: Boolean) {
        val old = if (reply) vm.manualAnswer else vm.draft
        val merged = if (old.isEmpty()) text else "$old\n\n$text"
        if (merged.encodeToByteArray().size > (if (reply) 1048576 else 65536)) {
            vm.error = if (reply) "追加后超过回复上限 1 MiB" else "追加后超过提问上限 64 KiB"
            return
        }
        if (reply) vm.manualAnswer = merged else vm.draft = merged
        vm.incoming = ""
        vm.panel = if (reply) "record" else ""
    }
    if (account != null) {
        Button({ insert(false) }, enabled = idle) { Text("追加到提问草稿") }
        if (account.optBoolean("web")) FilledTonalButton({ insert(true) },
            enabled = idle && vm.draft.isNotBlank()) { Text("追加到待保存的回复") }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        TextButton({ vm.panel = "" }, enabled = idle) { Text("稍后处理") }
        TextButton({ vm.incoming = ""; vm.panel = "" }, enabled = idle) { Text("丢弃分享") }
    }
}
