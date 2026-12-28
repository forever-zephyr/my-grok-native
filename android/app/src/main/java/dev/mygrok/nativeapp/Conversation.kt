package dev.mygrok.nativeapp

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject

@Composable private fun Response(vm: Client, turn: JSONObject) {
    val colors = MaterialTheme.colorScheme
    val body = vm.readingStyle()
    val text = remember(turn, colors, body) {
        buildAnnotatedString {
            val parts = turn.optJSONArray("spans")
            if (parts == null) append(turn.getString("a"))
            else for (i in 0 until parts.length()) {
                val part = parts.getJSONArray(i)
                val style = when (part.getString(0)) {
                    "heading" -> SpanStyle(fontSize = body.fontSize * 1.25f, fontWeight = FontWeight.Bold)
                    "link" -> SpanStyle(color = colors.primary, textDecoration = TextDecoration.Underline)
                    "strike" -> SpanStyle(textDecoration = TextDecoration.LineThrough)
                    "italic" -> SpanStyle(fontStyle = FontStyle.Italic)
                    "boldItalic" -> SpanStyle(fontStyle = FontStyle.Italic, fontWeight = FontWeight.Bold)
                    "bold" -> SpanStyle(fontWeight = FontWeight.Bold)
                    "quote", "label" -> SpanStyle(color = colors.primary)
                    "keyword" -> SpanStyle(color = colors.tertiary, fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.Bold, background = colors.surfaceContainerHigh)
                    "code" -> SpanStyle(fontFamily = FontFamily.Monospace, background = colors.surfaceContainerHigh)
                    else -> SpanStyle()
                }
                withStyle(style) { append(part.getString(1)) }
            }
        }
    }
    SelectionContainer { Text(text, style = body) }
}

@Composable private fun Versions(vm: Client, turn: JSONObject, side: String, save: (JSONObject,String) -> Unit) {
    val version = turn.optJSONObject("versions")?.optJSONObject(side) ?: return
    val index = version.getInt("selected")
    val count = version.getInt("count")
    val idle = vm.busy.isEmpty()
    fun task(op: String, target: Int) = command(op, vm.owner, vm.chat)
        .put("turn",turn.getString("id")).put("side",side).put("index",target)
    fun change(target: Int) {
        vm.execute(task("version",target).put("before",vm.state.optString("before"))
            .put("search",vm.state.optString("search")).put("page",vm.state.optInt("page")))
    }
    if (count > 1) {
        val label = if (side == "q") "提问" else "回复"
        Row(verticalAlignment = Alignment.CenterVertically) {
            TextButton({change(index-1)}, enabled=idle && index>0) { Text("上一版") }
            Text("$label · ${index+1} / $count", style=MaterialTheme.typography.labelLarge)
            TextButton({change(index+1)}, enabled=idle && index+1<count) { Text("下一版") }
        }
    }
    val files = version.optJSONArray("files") ?: return
    for (i in 0 until files.length()) {
        val item = files.getJSONObject(i)
        val name = item.getString("name")
        val available = item.getBoolean("available")
        Surface(onClick={save(task("attachment",index).put("file",i),name)},enabled=idle && available,
            shape=MaterialTheme.shapes.large,color=MaterialTheme.colorScheme.surfaceContainerHigh) {
            Row(Modifier.fillMaxWidth().padding(14.dp), verticalAlignment=Alignment.CenterVertically,
                horizontalArrangement=Arrangement.spacedBy(10.dp)) {
                Text(name,Modifier.weight(1f),maxLines=2,overflow=TextOverflow.Ellipsis)
                if (available && pictureMime(name) != null) {
                    TextButton({
                        vm.preview = PictureRequest(name, task = task("attachment", index).put("file", i))
                    }, enabled = idle) { Text("预览") }
                }
                Text(if(available) "另存附件" else "仅名称",style=MaterialTheme.typography.labelLarge)
            }
        }
    }
}

@Composable internal fun ConversationMessage(vm: Client, turn: JSONObject, side: String, save: (JSONObject,String) -> Unit) {
    Column(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        val match = vm.state.optJSONObject("match")
        val target = match ?: vm.state.optJSONObject("target")
        val label = if (side == "q") "提问" else "回复"
        val badges = buildList {
            if (target != null && target.optString("id") == turn.getString("id") && target.optString("side") == side)
                add(if (match != null) "查找结果" else "已定位到$label")
            if (side in turn.optString("marks")) add("★ 已收藏$label")
        }
        if (badges.isNotEmpty()) Text(badges.joinToString(" · "), color = MaterialTheme.colorScheme.primary,
            style = MaterialTheme.typography.labelLarge)
        val info = turn.optJSONObject("info")
        if (side == "q") {
            Surface(Modifier.align(Alignment.End).fillMaxWidth(.88f), shape = RoundedCornerShape(24.dp),
                color = MaterialTheme.colorScheme.primaryContainer) {
                SelectionContainer { Text(turn.getString("q"), Modifier.padding(16.dp), style = vm.readingStyle()) }
            }
            Versions(vm,turn,"q",save)
            info?.optJSONArray("files")?.let { names ->
                Text("附件 · " + List(names.length()) { names.getString(it) }.joinToString("、"),
                    style=MaterialTheme.typography.labelMedium)
            }
            return@Column
        }
        Response(vm, turn)
        Versions(vm,turn,"a",save)
        if (info != null) ResponseDetails(info)
        val available = vm.busy.isEmpty() && vm.current?.optBoolean("ready") == true
        Row(Modifier.horizontalScroll(rememberScrollState())) {
            TurnActions(vm, turn)
            TextButton({vm.reader.toggle(turn)}) {
                Text(if(vm.reader.reading==turn.getString("id")) "停止" else "朗读")
            }
            TextButton({ vm.branch(turn, false) }, enabled = available) { Text("编辑提问") }
            TextButton({ vm.branch(turn, true) }, enabled = available) { Text("重新生成") }
        }
    }
}

@Composable internal fun ChooseModel(vm: Client) {
    val selected = vm.state.optString("model").ifEmpty { vm.current?.getString("model").orEmpty() }
    var query by remember { mutableStateOf("") }
    val favorites = vm.state.getJSONArray("favorites")
    val stars = List(favorites.length()) { favorites.getString(it) }
    val choices = (stars + selected + vm.models).distinct().filter { it.contains(query.trim(), true) }
    val idle = vm.busy.isEmpty()
    fun update(id: String) {
        vm.execute(command("switchModel", vm.owner, vm.chat).put("model", id))
    }
    Text(if (vm.chat.isEmpty()) "新对话默认模型" else "切换当前对话模型", style = MaterialTheme.typography.headlineSmall)
    Text("当前模型 · $selected", style = MaterialTheme.typography.labelLarge)
    OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), singleLine = true,
        label = { Text("搜索或输入模型 ID") })
    Row {
        if (vm.busy == "models") TextButton(vm::cancel) { Text("停止加载") }
        else TextButton({ vm.execute(command("models", vm.owner)) },
            enabled = idle && vm.current?.optBoolean("ready") == true) { Text("刷新可用模型") }
        if (query.isNotBlank()) TextButton({ update(query.trim()) }, enabled = idle) { Text("使用输入的 ID") }
    }
    if (choices.isEmpty()) Text("没有匹配的模型，可直接填写完整 ID")
    choices.take(100).forEach { id ->
        Surface(onClick = { update(id) }, enabled = idle, shape = RoundedCornerShape(18.dp),
            color = if (selected == id) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainer) {
            Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(id, Modifier.weight(1f), maxLines = 2, overflow = TextOverflow.Ellipsis)
                TextButton({
                    vm.execute(command("favorite", vm.owner, vm.chat).put("model",id).put("enabled",id !in stars))
                }, enabled = idle) { Text(if (id in stars) "取消收藏" else "收藏") }
            }
        }
    }
    if (choices.size > 100) Text("已显示前 100 项，请输入关键词缩小范围")
}

@Composable internal fun BackupPassword(importing: Boolean, dismiss: () -> Unit, proceed: (String,Boolean) -> Unit) {
    var password by remember { mutableStateOf("") }
    var originals by remember { mutableStateOf(false) }
    var again by remember { mutableStateOf("") }
    val valid = password.isEmpty() || password.encodeToByteArray().size in 12..256
    val match = importing || password.isEmpty() || password == again
    val keyboard = androidx.compose.foundation.text.KeyboardOptions(keyboardType = androidx.compose.ui.text.input.KeyboardType.Password)
    val mask = androidx.compose.ui.text.input.PasswordVisualTransformation()
    AlertDialog(onDismissRequest = dismiss,
        title = { Text(if (importing) "导入备份" else "备份保护") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()),verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(if (importing) "加密备份请输入密码。普通 JSON 和旧版 ZIP 请留空。旧版会导入可用的问答版本。"
                     else "建议设置密码。留空将导出明文对话和提示词。请妥善保管密码，遗忘后无法找回。")
                OutlinedTextField(password,{password=it}, singleLine=true, label={Text("备份密码（可选）")},
                    keyboardOptions=keyboard, visualTransformation=mask, isError=!valid)
                if(!valid) Text("密码长度须为 12 至 256 个 UTF-8 字节")
                if(!importing && password.isNotEmpty()) OutlinedTextField(again,{again=it}, singleLine=true,
                    label={Text("确认密码")},keyboardOptions=keyboard,visualTransformation=mask,isError=again.isNotEmpty() && !match)
                Surface(onClick={originals=!originals},shape=MaterialTheme.shapes.large,
                    color=MaterialTheme.colorScheme.surfaceContainerHigh) {
                    Row(Modifier.fillMaxWidth().padding(12.dp),verticalAlignment=Alignment.CenterVertically) {
                        Text(if(importing) "恢复备份中的附件原件" else "包含已恢复的附件原件",Modifier.weight(1f))
                        Checkbox(originals,onCheckedChange=null)
                    }
                }
                if(originals) Text(if(importing) "合计最多 8 MiB。原件明文保存在应用本地，不会自动上传。"
                    else "附件合计最多 8 MiB，必须设置备份密码。",style=MaterialTheme.typography.bodySmall)
            }
        },
        confirmButton = { TextButton({proceed(password,originals)}, enabled=valid && match && (importing || !originals || password.isNotEmpty())){
            Text(if(importing) "选择文件" else if(password.isEmpty()) "明文导出" else "加密导出")
        }},
        dismissButton = { TextButton(dismiss){Text("取消")} })
}

@Composable internal fun ContextSettings(vm: Client) {
    val initial = vm.state.getJSONObject("context")
    val review = initial.getBoolean("review")
    val defaults = vm.chat.isEmpty()
    var prompt by remember(initial) { mutableStateOf(initial.getString("prompt")) }
    var follow by remember(initial) { mutableStateOf(vm.state.optBoolean("follow", true)) }
    var rounds by remember(initial) { mutableIntStateOf(initial.getInt("rounds")) }
    val bytes = remember(prompt) { prompt.encodeToByteArray().size }
    val idle = vm.busy.isEmpty()
    Text(if (defaults) "新对话默认设置" else "当前对话的上下文", style = MaterialTheme.typography.headlineSmall)
    Text(if (defaults) "仅用于此账号的新对话，已有对话保持原设置。"
         else "从下一条消息生效。新分支也会沿用此设置。", style = MaterialTheme.typography.bodyMedium)
    if (review) {
        Text("导入的提示词尚未启用。请核对全文，或清空后保存。", color = MaterialTheme.colorScheme.error)
    }
    OutlinedTextField(prompt, { prompt = it }, Modifier.fillMaxWidth(), enabled = idle,
        label = { Text("系统提示词") }, minLines = 3, maxLines = 7, isError = bytes > 8192,
        supportingText = { Text("$bytes / 8192 字节 · 会随每条消息发送，勿填密钥") })
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainer) {
        Column(Modifier.fillMaxWidth().padding(16.dp)) {
            Text(if (rounds == 0) "不发送历史消息" else "最多带上最近 $rounds 轮问答",
                style = MaterialTheme.typography.titleMedium)
            Slider(rounds.toFloat(), { rounds = kotlin.math.round(it).toInt() },
                valueRange = 0f..20f, steps = 19, enabled = idle)
            Text("0 到 20 轮，最多 256 KiB。不会删除本地历史。", style = MaterialTheme.typography.bodySmall)
        }
    }
    if (defaults) Surface(onClick = { follow = !follow }, enabled = idle,
        shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainer) {
        Row(Modifier.fillMaxWidth().padding(16.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("自动跟随新回复", style = MaterialTheme.typography.titleMedium)
                Text("应用到此账号的所有对话，生成时可随时暂停。", style = MaterialTheme.typography.bodySmall)
            }
            Switch(checked = follow, onCheckedChange = null)
        }
    }
    Button({
        val value = JSONObject().put("prompt", prompt).put("rounds", rounds)
        val cmd = command("context", vm.owner, vm.chat).put("context", value)
        if (defaults) cmd.put("follow", follow)
        vm.execute(cmd
            .put("page", vm.state.optInt("page")).put("before", vm.state.optString("before"))
            .put("search", vm.state.optString("search")))
    }, modifier = Modifier.fillMaxWidth(), enabled = idle && bytes <= 8192) {
        Text(if (review && prompt.isNotBlank()) "确认并启用" else "保存设置")
    }
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
        TextButton({ prompt = ""; rounds = 20; follow = true }, enabled = idle) { Text("恢复默认") }
        TextButton({ vm.panel = "" }, enabled = idle) { Text("取消") }
    }
}
