package dev.mygrok.nativeapp

import android.content.ClipData
import android.content.ClipboardManager
import android.widget.Toast
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject

private fun Client.atPage(op: String) = command(op, owner, chat).put("page", state.optInt("page"))
    .put("search", state.optString("search")).put("before", state.optString("before"))

private fun Client.findTurn(query: String, direction: String = "") {
    val cmd = atPage("find").put("query", query.trim()).put("direction", direction)
    if (direction.isNotEmpty()) cmd.put("turn", state.getJSONObject("match").getString("id"))
    execute(cmd)
}

@Composable internal fun FindPanel(vm: Client) {
    var query by remember { mutableStateOf(vm.state.optJSONObject("match")?.optString("query").orEmpty()) }
    val tooLong = query.trim().encodeToByteArray().size > 256
    val valid = query.isNotBlank() && !tooLong && vm.busy.isEmpty()
    Text("查找当前对话", style = MaterialTheme.typography.headlineSmall)
    OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), singleLine = true,
        enabled = vm.busy.isEmpty(), isError = tooLong, label = { Text("查找内容") },
        supportingText = { Text(if (tooLong) "最多 256 个 UTF-8 字节" else "查找全部历史页中当前选中的提问与回复") },
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
        keyboardActions = KeyboardActions(onSearch = { if (valid) vm.findTurn(query) }))
    Button({ vm.findTurn(query) }, enabled = valid, modifier = Modifier.fillMaxWidth()) { Text("查找") }
}

@Composable internal fun MatchBar(vm: Client, match: JSONObject) {
    val query = match.getString("query")
    val idle = vm.busy.isEmpty()
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.secondaryContainer) {
        Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp)) {
            val side = if (match.getString("side") == "q") "提问" else "回复"
            val preview = match.getJSONObject("preview")
            val colors = MaterialTheme.colorScheme
            Text(buildAnnotatedString {
                append("$side · ")
                append(preview.getString("prefix"))
                withStyle(SpanStyle(background = colors.primary, color = colors.onPrimary, fontWeight = FontWeight.Bold)) {
                    append(preview.getString("hit"))
                }
                append(preview.getString("suffix"))
            }, maxLines = 2,
                overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
            Row(Modifier.horizontalScroll(rememberScrollState()), verticalAlignment = Alignment.CenterVertically) {
                TextButton({ vm.panel = "find" }, enabled = idle) { Text("重查") }
                TextButton({ vm.findTurn(query, "older") }, enabled = idle && match.getBoolean("older")) { Text("更早") }
                TextButton({ vm.findTurn(query, "newer") }, enabled = idle && match.getBoolean("newer")) { Text("较新") }
                TextButton({ vm.readPage("") }, enabled = idle) { Text("回到最新") }
            }
        }
    }
}

internal fun Client.copyText(context: android.content.Context, text: String, label: String, sensitive: Boolean = false): Boolean {
    return try {
        val clip = ClipData.newPlainText(label, text)
        if (sensitive) clip.description.extras = android.os.PersistableBundle().apply {
            putBoolean("android.content.extra.IS_SENSITIVE", true)
        }
        checkNotNull(context.getSystemService(ClipboardManager::class.java)).setPrimaryClip(clip)
        if (android.os.Build.VERSION.SDK_INT < 33)
            Toast.makeText(context, "已复制$label", Toast.LENGTH_SHORT).show()
        true
    } catch (_: Exception) {
        error = "无法访问剪贴板"
        false
    }
}

@Composable internal fun TurnActions(vm: Client, turn: JSONObject) {
    val context = LocalContext.current
    val id = turn.getString("id")
    val idle = vm.busy.isEmpty()
    var menu by remember(turn) { mutableStateOf(false) }
    var deleting by remember(turn) { mutableStateOf(false) }
    var choosing by remember(turn) { mutableStateOf(false) }
    val blocks = remember(turn) { turn.optJSONArray("blocks")?.rows().orEmpty() }
    fun copy(text: String, label: String) = vm.copyText(context, text, label)
    fun quote(side: String) {
        menu = false
        vm.execute(vm.atPage("quote").put("turn", id).put("side", side).put("text", vm.draft).put("fork", vm.fork))
    }
    TextButton({ copy(turn.getString("a"), "回复") }) { Text("复制") }
    Box {
        TextButton({ menu = true }, enabled = idle) { Text("更多") }
        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
            DropdownMenuItem(text = { Text("引用回复") }, onClick = { quote("a") })
            DropdownMenuItem(text = { Text("引用提问") }, onClick = { quote("q") })
            DropdownMenuItem(text = { Text("复制提问") }, onClick = { menu = false; copy(turn.getString("q"), "提问") })
            for (side in listOf("a", "q")) {
                val marked = side in turn.optString("marks")
                val label = if (side == "a") "回复" else "提问"
                DropdownMenuItem(text = { Text(if (marked) "取消收藏$label" else "收藏$label") }, onClick = {
                    menu = false
                    vm.execute(command("mark", vm.owner, vm.chat).put("turn", id)
                        .put("side", side).put("enabled", !marked))
                })
            }
            DropdownMenuItem(text = { Text("删除此轮", color = MaterialTheme.colorScheme.error) },
                onClick = { menu = false; deleting = true })
        }
    }
    if (blocks.isNotEmpty()) TextButton({
        if (blocks.size == 1) copy(blocks.first().getString("text"), "代码") else choosing = true
    }) { Text(if (blocks.size == 1) "复制代码" else "复制代码 · ${blocks.size}") }
    if (choosing) AlertDialog(onDismissRequest = { choosing = false }, title = { Text("选择代码块") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                blocks.forEachIndexed { index, block ->
                    Surface(onClick = { choosing = false; copy(block.getString("text"), "代码") },
                        shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainerHigh) {
                        Column(Modifier.fillMaxWidth().padding(12.dp)) {
                            Text("${index+1} · " + block.getString("lang").ifEmpty { "代码" },
                                style = MaterialTheme.typography.labelLarge)
                            Text(block.getString("text").take(140), maxLines = 2, overflow = TextOverflow.Ellipsis,
                                fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
            }
        }, confirmButton = { TextButton({ choosing = false }) { Text("取消") } })
    if (deleting) AlertDialog(onDismissRequest = { deleting = false }, title = { Text("删除这一轮问答？") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(turn.getString("q"), maxLines = 2, overflow = TextOverflow.Ellipsis)
                Text("本机将删除这轮问答、收藏、所有候选版本及该轮恢复的附件。标题、草稿中的引用、其他轮次和独立分支会保留。删除后无法撤销。")
            }
        },
        confirmButton = { TextButton({
            deleting = false
            vm.execute(vm.atPage("deleteTurn").put("turn", id))
        }, enabled = idle) { Text("确认删除", color = MaterialTheme.colorScheme.error) } },
        dismissButton = { TextButton({ deleting = false }) { Text("取消") } })
}

@Composable internal fun MessageIndex(vm: Client) {
    val index = vm.messageIndex
    val saved = index.getBoolean("saved")
    val page = index.getInt("page")
    val rows = index.getJSONArray("items").rows()
    val idle = vm.busy.isEmpty()
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(if (saved) "消息收藏" else "对话目录", Modifier.weight(1f), style = MaterialTheme.typography.headlineSmall)
        TextButton({ vm.panel = if (saved) "history" else "title" }, enabled = idle) { Text("返回") }
    }
    Text(if (saved) "此账号的全部文件夹 · 最近收藏在前" else "按提问定位 · 最新在前",
        style = MaterialTheme.typography.bodySmall)
    if (rows.isEmpty()) Text("在回复下方点「更多」，可分别收藏提问和回复。")
    if (page > 0 || index.getBoolean("more")) Row(verticalAlignment = Alignment.CenterVertically) {
        TextButton({ vm.loadIndex(saved, page - 1) }, enabled = idle && page > 0) { Text("上一页") }
        Text("第 ${page + 1} 页")
        TextButton({ vm.loadIndex(saved, page + 1) }, enabled = idle && index.getBoolean("more")) { Text("下一页") }
    }
    rows.forEachIndexed { i, row ->
        val side = row.getString("side")
        Surface(onClick = {
            vm.execute(command("jump", vm.owner, row.getString("chat"))
                .put("turn", row.getString("turn")).put("side", side))
        }, enabled = idle, shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainerHigh) {
            Column(Modifier.fillMaxWidth().padding(14.dp)) {
                if (saved) Text((if (side == "q") "提问" else "回复") + " · " + row.getString("title"),
                    style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary,
                    maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text((if (saved) "" else "${page * 30 + i + 1}  ") + row.getString("preview"),
                    maxLines = 3, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium)
            }
        }
    }
}
