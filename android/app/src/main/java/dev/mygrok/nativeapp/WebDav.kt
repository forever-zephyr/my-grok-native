package dev.mygrok.nativeapp

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp

@Composable
internal fun WebDav(vm: Client, idle: Boolean) {
    val saved = vm.state.optJSONObject("dav")
    val previous = saved?.optString("url").orEmpty()
    val login = saved?.optString("user").orEmpty()
    var url by remember { mutableStateOf(previous) }
    var user by remember { mutableStateOf(login) }
    var auth by remember { mutableStateOf("") }
    var password by remember { mutableStateOf("") }
    var keep by remember { mutableStateOf(previous.isNotEmpty()) }
    var confirm by remember { mutableStateOf("") }
    val reuse = previous.isNotEmpty() && url.trim() == previous && user.trim() == login &&
        password.isEmpty() && auth.isEmpty()
    val ready = idle && url.trim().startsWith("https://") && (reuse ||
        (password.encodeToByteArray().size in 12..256 && user.isBlank() == auth.isEmpty()))
    fun run(action: String) {
        confirm = ""
        vm.execute(command("dav", vm.owner, vm.chat).put("url", url.trim()).put("user", user.trim())
            .put("auth", auth).put("password", password).put("remember", keep).put("reuse", reuse)
            .put("action", action).put("confirmed", action == "history"))
    }
    Text("WebDAV 配置同步", style = MaterialTheme.typography.headlineSmall)
    Text("同步全部账号设置、代理地址、提示词与收藏。对话、API Key 和登录凭据留在本机。请先在服务器建好目录。")
    OutlinedTextField(url, { url = it }, Modifier.fillMaxWidth(), singleLine = true, enabled = idle,
        label = { Text("HTTPS 文件地址") }, placeholder = { Text("https://host/dav/mygrok.json") },
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri))
    OutlinedTextField(user, { user = it }, Modifier.fillMaxWidth(), singleLine = true, enabled = idle,
        label = { Text("WebDAV 用户名（可选）") })
    val keyboard = KeyboardOptions(keyboardType = KeyboardType.Password)
    val mask = PasswordVisualTransformation()
    OutlinedTextField(auth, { auth = it }, Modifier.fillMaxWidth(), singleLine = true, enabled = idle,
        label = { Text("WebDAV 密码") }, visualTransformation = mask, keyboardOptions = keyboard)
    OutlinedTextField(password, { password = it }, Modifier.fillMaxWidth(), singleLine = true, enabled = idle,
        label = { Text("同步加密密码") }, visualTransformation = mask, keyboardOptions = keyboard,
        supportingText = { Text(if (reuse) "两项留空将使用本机已保存的密码" else "各设备使用同一加密密码，12 至 256 个 UTF-8 字节") })
    Row {
        Checkbox(keep, { keep = it }, enabled = idle)
        Text("用系统密钥保护并记住密码", Modifier.padding(top = 12.dp))
    }
    if (!idle) {
        LinearProgressIndicator(Modifier.fillMaxWidth())
        TextButton(vm::cancel) { Text("取消同步") }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button({ run("sync") }, enabled = ready) { Text("双向同步") }
        FilledTonalButton({ run("check") }, enabled = ready) { Text("测试连接") }
    }
    Text("两端有冲突时，选择同一账号以哪端为准。各端独有的账号都会保留。", style = MaterialTheme.typography.bodySmall)
    Row {
        TextButton({ confirm = "push" }, enabled = ready && vm.accounts.isNotEmpty()) { Text("上传") }
        TextButton({ confirm = "pull" }, enabled = ready) { Text("下载") }
        TextButton({ confirm = "both" }, enabled = ready) { Text("保留两份") }
    }
    if (vm.owner.isNotEmpty()) FilledTonalButton({ confirm = "history" }, enabled = ready) {
        Text("单独同步当前账号文字历史")
    }
    TextButton({ confirm = "undo" }, enabled = idle) { Text("恢复上次本机配置") }
    if (previous.isNotEmpty()) TextButton({ run("forget") }, enabled = idle) { Text("清除已保存的登录设置") }
    TextButton({ vm.panel = "accounts" }, enabled = idle) { Text("返回账号") }
    if (confirm.isNotEmpty()) AlertDialog(onDismissRequest = { confirm = "" },
        title = { Text("确认操作") },
        text = { Text(when (confirm) {
            "push" -> "同一账号以本机配置覆盖远端。"
            "pull" -> "同一账号以远端配置覆盖本机，不会删除对话。"
            "history" -> "加密同步「${vm.current?.optString("name")}」的全部文字问答和标题？不含附件。对话分歧将保留两份，删除不会同步。"
            "both" -> "同一账号有冲突时，将远端配置另存为新账号，需要重新登录。"
            else -> "恢复最近一次导入或同步前的本机配置，保留新增账号。"
        }) },
        confirmButton = { TextButton({ run(confirm) }) { Text("继续") } },
        dismissButton = { TextButton({ confirm = "" }) { Text("取消") } })
}
