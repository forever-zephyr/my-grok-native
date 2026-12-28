package dev.mygrok.nativeapp

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.json.JSONArray
import org.json.JSONObject

@Composable internal fun darkReading(theme: String?) = when (theme) {
    "light" -> false
    "dark" -> true
    else -> isSystemInDarkTheme()
}

@Composable private fun readingStyle(size: Int, loose: Boolean): TextStyle {
    val scale = size / 100f
    return MaterialTheme.typography.bodyLarge.copy(
        fontSize = (16 * scale).sp,
        lineHeight = ((if (loose) 29 else 24) * scale).sp
    )
}

@Composable internal fun Client.readingStyle(): TextStyle {
    val prefs = state.optJSONObject("preferences")
    return readingStyle(prefs?.optInt("size", 100) ?: 100, prefs?.optBoolean("loose") == true)
}

private data class Starter(val title: String, val prompt: String)

@Composable internal fun PreferencesPanel(vm: Client) {
    val saved = vm.state.getJSONObject("preferences")
    var theme by remember(saved) { mutableStateOf(saved.getString("theme")) }
    var size by remember(saved) { mutableIntStateOf(saved.getInt("size")) }
    var loose by remember(saved) { mutableStateOf(saved.getBoolean("loose")) }
    val entries = remember(saved) {
        saved.getJSONArray("starters").rows().map { Starter(it.getString("title"), it.getString("prompt")) }.toMutableStateList()
    }
    var selected by remember { mutableIntStateOf(0) }
    var reset by remember { mutableStateOf(false) }
    val idle = vm.busy.isEmpty()
    val entry = entries[selected]
    val titles = entries.map { it.title.trim() }
    val invalid = entries.indices.firstOrNull { i ->
        val title = titles[i]
        title.isEmpty() || title.encodeToByteArray().size > 48 || titles.count { it == title } > 1 ||
            entries[i].prompt.isBlank() || entries[i].prompt.encodeToByteArray().size > 4096
    }
    Text("外观与快捷开场", style = MaterialTheme.typography.headlineSmall)
    Text("仅应用于「${vm.current?.getString("name")}」", style = MaterialTheme.typography.bodyMedium)
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for ((value, label) in listOf("system" to "跟随系统", "light" to "浅色", "dark" to "深色")) {
            FilterChip(theme == value, { theme = value }, { Text(label) }, enabled = idle)
        }
    }
    Text("消息字号", style = MaterialTheme.typography.titleMedium)
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for (value in listOf(90, 100, 115, 130)) {
            FilterChip(size == value, { size = value }, { Text("$value%") }, enabled = idle)
        }
    }
    Surface(onClick = { loose = !loose }, enabled = idle, shape = MaterialTheme.shapes.large,
        color = MaterialTheme.colorScheme.surfaceContainer) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Text("宽松行距", Modifier.weight(1f))
            Switch(checked = loose, onCheckedChange = null)
        }
    }
    val colors = if (darkReading(theme)) darkColorScheme() else lightColorScheme()
    Surface(shape = MaterialTheme.shapes.large, color = colors.surfaceContainerHigh, contentColor = colors.onSurface) {
        Text("阅读预览\n提问和回复将使用这个字号和行距。", Modifier.fillMaxWidth().padding(16.dp),
            style = readingStyle(size, loose))
    }
    Text("快捷开场", style = MaterialTheme.typography.titleMedium)
    Text("点击开场只会填入草稿。内容会随账号备份导出，请勿填写密钥。", style = MaterialTheme.typography.bodySmall)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        entries.indices.forEach { i ->
            FilterChip(i == selected, { selected = i }, { Text("开场 ${i + 1}") }, enabled = idle)
        }
    }
    key(selected) {
        OutlinedTextField(entry.title, { entries[selected] = entries[selected].copy(title = it) },
            Modifier.fillMaxWidth(), enabled = idle, singleLine = true, label = { Text("开场名称") })
        OutlinedTextField(entry.prompt, { entries[selected] = entries[selected].copy(prompt = it) },
            Modifier.fillMaxWidth(), enabled = idle, minLines = 2, maxLines = 6, label = { Text("开场内容") })
    }
    if (invalid != null) Text("请检查开场 ${invalid + 1}。名称须唯一，最多 48 字节。内容不能为空，最多 4096 字节。",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
    Button({
        val prompts = JSONArray()
        entries.forEach { prompts.put(JSONObject().put("title", it.title.trim()).put("prompt", it.prompt)) }
        val prefs = JSONObject().put("theme", theme).put("size", size).put("loose", loose).put("starters", prompts)
        vm.execute(command("preferences", vm.owner).put("preferences", prefs))
    }, Modifier.fillMaxWidth(), enabled = idle && invalid == null) { Text("保存偏好") }
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
        TextButton({ reset = true }, enabled = idle) { Text("还原外观与开场") }
        TextButton({ vm.panel = "" }, enabled = idle) { Text("取消") }
    }
    if (reset) AlertDialog(onDismissRequest = { reset = false }, title = { Text("还原外观与快捷开场？") },
        text = { Text("将立即恢复此账号的默认外观和三个内置开场，草稿和对话会保留。") },
        confirmButton = { TextButton({
            reset = false
            vm.execute(command("preferences", vm.owner).put("reset", true))
        }) { Text("确认还原") } },
        dismissButton = { TextButton({ reset = false }) { Text("取消") } })
}
