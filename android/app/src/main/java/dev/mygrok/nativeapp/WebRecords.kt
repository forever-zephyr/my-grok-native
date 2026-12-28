package dev.mygrok.nativeapp

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.net.Uri
import android.os.PersistableBundle
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

@Composable internal fun WebEntry(vm: Client, idle: Boolean) {
    FilledTonalButton({ vm.editWeb() }, enabled = idle) { Text("官网模式 · 无需 API Key") }
}

@Composable internal fun WebEditor(vm: Client, idle: Boolean) {
    val p = vm.editing
    var name by remember(p) { mutableStateOf(p?.getString("name") ?: "Grok 官网") }
    var warn by remember { mutableStateOf(false) }
    fun save() {
        val cmd = command("saveWeb", p?.getString("id").orEmpty()).put("name", name)
        if (p != null) cmd.put("returnOwner", vm.owner).put("chat", vm.chat)
        vm.execute(cmd)
    }
    Text("官网模式", style = MaterialTheme.typography.headlineSmall)
    Text("在官方 App 或浏览器登录、提问。返回这里粘贴回复，可在本机搜索、收藏和导出。")
    Text("这里的名称仅用于整理本地记录，不会隔离或切换官网账号。官网使用外部应用的网络设置，不自动同步历史。", style = MaterialTheme.typography.bodySmall)
    OutlinedTextField(name, { name = it }, Modifier.fillMaxWidth(), enabled = idle, singleLine = true,
        label = { Text("本地名称") })
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button({ if (p == null && vm.hasPendingExtras) warn = true else save() },
            enabled = idle && name.isNotBlank()) { Text(if (p == null) "创建本地记录" else "保存名称") }
        TextButton({ vm.panel = "" }, enabled = idle) { Text("取消") }
    }
    if (p != null) TextButton({ vm.panel = "deleteAccount" }, enabled = idle) { Text("删除本地记录") }
    if (warn) SwitchWarning(name, { warn = false }) { warn = false; save() }
}

@Composable internal fun WebLaunch(vm: Client, modifier: Modifier, idle: Boolean) {
    val context = LocalContext.current
    val copy = vm.draft.isNotBlank()
    val link = vm.state.optString("webLink")
    FilledTonalButton({
        if (copy) {
            val clip = ClipData.newPlainText("提问", vm.draft)
            clip.description.extras = PersistableBundle().apply {
                putBoolean("android.content.extra.IS_SENSITIVE", true)
            }
            try {
                checkNotNull(context.getSystemService(ClipboardManager::class.java)).setPrimaryClip(clip)
            } catch (_: Exception) {
                vm.error = "无法复制提问，请手动复制。"
                return@FilledTonalButton
            }
        }
        vm.flushDraft()
        // Only the root or an owner-scoped conversation URL validated by the C++ core.
        try {
            context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(link.ifEmpty { "https://grok.com/" }))
                .addCategory(Intent.CATEGORY_BROWSABLE))
        } catch (_: Exception) {
            vm.error = "无法打开官网，请使用浏览器访问 https://grok.com/。提问已保留。"
        }
    }, modifier, enabled = idle) { Text(when {
        copy && link.isNotEmpty() -> "复制并继续官网对话"
        link.isNotEmpty() -> "继续官网对话"
        copy -> "复制提问并打开官网"
        else -> "打开 Grok 官网"
    }) }
}

@Composable internal fun RecordAnswer(vm: Client, idle: Boolean) {
    Text("记录这一轮", style = MaterialTheme.typography.headlineSmall)
    Text(vm.draft.ifBlank { "请返回补充提问后再保存问答" }, maxLines = 3, overflow = TextOverflow.Ellipsis)
    OutlinedTextField(vm.manualAnswer, vm::changeReply, Modifier.fillMaxWidth(), enabled = idle,
        label = { Text("粘贴或输入回复") }, minLines = 4, maxLines = 9)
    Text("回复草稿自动明文保存在本机，不参与同步。点「保存问答」后才加入历史。", style = MaterialTheme.typography.bodySmall)
    Row {
        Button({
            vm.execute(command("record", vm.owner, vm.chat).put("text", vm.draft).put("answer", vm.manualAnswer))
        }, enabled = idle && vm.manualAnswer.isNotBlank() && vm.draft.isNotBlank()) { Text("保存问答") }
        TextButton({ vm.panel = "" }, enabled = idle) { Text("返回") }
    }
}
