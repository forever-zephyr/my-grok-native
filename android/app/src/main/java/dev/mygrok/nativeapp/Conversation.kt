package dev.mygrok.nativeapp

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject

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
        val web = vm.current?.optBoolean("web") == true
        if (web) Text("手动记录的回复", style = MaterialTheme.typography.labelMedium)
        Response(vm, turn)
        Versions(vm,turn,"a",save)
        if (info != null) ResponseDetails(info)
        val available = vm.busy.isEmpty() && vm.current?.optBoolean("ready") == true
        Row(Modifier.horizontalScroll(rememberScrollState())) {
            TurnActions(vm, turn)
            TextButton({vm.reader.toggle(turn)}) {
                Text(if(vm.reader.reading==turn.getString("id")) "停止" else "朗读")
            }
            if (!web) TextButton({ vm.branch(turn, false) }, enabled = available) { Text("编辑提问") }
            if (!web) TextButton({ vm.branch(turn, true) }, enabled = available) { Text("重新生成") }
        }
    }
}

private const val ModelPageSize = 24
private val manualModelId = Regex("[A-Za-z0-9_.:-]{1,128}")

@OptIn(ExperimentalLayoutApi::class)
@Composable internal fun ChooseModel(vm: Client) {
    val active = remember(vm.state) { vm.current }
    val selectedId = vm.state.optString("model").ifBlank { active?.optString("model").orEmpty() }.trim()
    var query by rememberSaveable(vm.owner, vm.chat) { mutableStateOf("") }
    var onlyFavorites by rememberSaveable(vm.owner, vm.chat) { mutableStateOf(false) }
    var limit by rememberSaveable(vm.owner, vm.chat, query, onlyFavorites) { mutableIntStateOf(ModelPageSize) }
    val focus = LocalFocusManager.current
    val stars = remember(vm.state) {
        val favorites = vm.state.optJSONArray("favorites")
        buildSet<String> {
            if (favorites != null) for (i in 0 until favorites.length()) {
                val id = favorites.optString(i).trim()
                if (id.isNotEmpty()) add(id)
            }
        }
    }
    val gpt = active?.optBoolean("chatgpt") == true
    val catalog = remember(vm.models) { vm.models.map { it.trim() }.filter(String::isNotEmpty).toSet() }
    // For ChatGPT neither an old selection nor a saved favorite grants access to a model.
    val allowedCurrent = selectedId.isNotEmpty() && (!gpt || selectedId in catalog)
    val ordered = remember(vm.models, selectedId, stars, gpt) {
        buildSet<String> {
            if (allowedCurrent) add(selectedId)
            for (id in stars) if (!gpt || id in catalog) add(id)
            addAll(catalog)
        }.toList()
    }
    val input = query.trim()
    val names = vm.modelNames
    val choices = remember(ordered, names, stars, input, onlyFavorites) {
        val words = input.split(Regex("\\s+")).filter(String::isNotEmpty)
        ordered.filter { id ->
            (!onlyFavorites || id in stars) && words.all { word ->
                id.contains(word, true) || names.optString(id).contains(word, true)
            }
        }
    }
    val manual = !gpt && input.isNotEmpty()
    val validId = manualModelId.matches(input)
    val idle = vm.busy.isEmpty()
    fun clearFilters() {
        query = ""
        onlyFavorites = false
        focus.clearFocus()
    }
    fun update(id: String) {
        focus.clearFocus()
        vm.execute(command("switchModel", vm.owner, vm.chat).put("model", id))
    }
    Text(if (vm.chat.isEmpty()) "新对话默认模型" else "切换当前对话模型", style = MaterialTheme.typography.headlineSmall)
    if (gpt) TextButton(vm::managePlan) { Text("使用 ChatGPT 套餐 · 管理额度 ↗") }
    if (allowedCurrent) Text("当前模型 · $selectedId", maxLines = 2, overflow = TextOverflow.Ellipsis,
        style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
    OutlinedTextField(query, { query = it }, Modifier.fillMaxWidth(), singleLine = true,
        label = { Text(if (gpt) "搜索可用模型" else "搜索或输入模型 ID", maxLines = 1, overflow = TextOverflow.Ellipsis) },
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
        keyboardActions = KeyboardActions(onSearch = { focus.clearFocus() }),
        trailingIcon = { if (query.isNotEmpty()) TextButton({ query = "" }) { Text("清空搜索") } })
    FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        FilterChip(onlyFavorites, { onlyFavorites = !onlyFavorites; focus.clearFocus() }, { Text("只看收藏") })
        if (manual) TextButton({ update(input) }, enabled = idle && validId) { Text("使用输入的 ID") }
        if (vm.busy == "models") TextButton(vm::cancel) { Text("停止加载") }
        else TextButton({ vm.execute(command("models", vm.owner)) },
            enabled = idle && active?.optBoolean("ready") == true) { Text("刷新可用模型") }
    }
    if (manual && !validId) Text("模型 ID 仅支持 1 至 128 个英文字母、数字或 -_.:",
        style = MaterialTheme.typography.bodySmall,
        color = if (choices.isEmpty()) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
    if (choices.isEmpty() && idle) {
        Text(when {
            onlyFavorites -> "没有匹配的收藏模型"
            gpt -> "没有匹配的模型，请刷新"
            else -> "没有匹配的模型，可直接填写完整 ID"
        })
        if (onlyFavorites || query.isNotEmpty()) TextButton(::clearFilters) { Text("清空筛选") }
    } else if (choices.isNotEmpty()) {
        Text("显示 ${minOf(choices.size, limit)} / ${choices.size} 个模型",
            style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    choices.take(limit).forEach { id ->
        key(id) {
            val name = names.optString(id).trim().ifBlank { id }
            val current = selectedId == id
            Surface(onClick = { update(id) }, modifier = Modifier.semantics { selected = current },
                enabled = idle, shape = RoundedCornerShape(18.dp),
                color = if (current) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainer) {
                Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp, top = 6.dp, bottom = 6.dp),
                    verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(name, maxLines = 2, overflow = TextOverflow.Ellipsis)
                        if (name != id) Text(id, maxLines = 2, overflow = TextOverflow.Ellipsis,
                            style = MaterialTheme.typography.bodySmall)
                    }
                    TextButton({
                        vm.execute(command("favorite", vm.owner, vm.chat).put("model",id).put("enabled",id !in stars))
                    }, enabled = idle) { Text(if (id in stars) "取消收藏" else "收藏") }
                }
            }
        }
    }
    if (choices.size > limit) TextButton({ limit += ModelPageSize }) {
        Text("显示更多模型（还剩 ${choices.size - limit}）")
    }
}

@Composable internal fun BackupPassword(importing: Boolean, config: Boolean, dismiss: () -> Unit,
    historyCount: Int = 0, proceed: (String,Boolean) -> Unit) {
    var password by remember { mutableStateOf("") }
    var originals by remember { mutableStateOf(false) }
    var again by remember { mutableStateOf("") }
    val bytes = remember(password) { password.encodeToByteArray().size }
    val validLength = password.isEmpty() || bytes in 12..256
    val passwordNewline = '\r' in password || '\n' in password
    val confirmationNewline = !importing && ('\r' in again || '\n' in again)
    val match = importing || password == again
    // Keep both fields visible until both are empty so clearing just the first cannot enable plain export.
    val confirming = !importing && (password.isNotEmpty() || again.isNotEmpty())
    val canProceed = validLength && !passwordNewline && !confirmationNewline && match &&
        (importing || !originals || password.isNotEmpty())
    val keyboard = KeyboardOptions(keyboardType = KeyboardType.Password, imeAction = ImeAction.Done)
    val mask = PasswordVisualTransformation()
    AlertDialog(onDismissRequest = dismiss,
        title = { Text(if (importing) "导入备份或配置" else if (config) "仅导出配置" else "备份保护") },
        text = {
            val focus = LocalFocusManager.current
            val actions = KeyboardActions(onDone = { focus.clearFocus() })
            Column(Modifier.verticalScroll(rememberScrollState()),verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (historyCount > 0) Text("已选 $historyCount 条对话，草稿不会导出。备份含账号名称、模型和代理地址。",
                    style = MaterialTheme.typography.bodyMedium)
                Text(if (importing) "选文件后可预览并勾选账号，确认前不会写入。加密文件请输入密码，普通文件留空。"
                     else if (config) "包含提示词和代理地址，不含对话与凭据。留空会导出明文。"
                     else "建议设置密码。留空将导出明文对话和提示词。请妥善保管密码，遗忘后无法找回。")
                OutlinedTextField(password, { password = it }, Modifier.fillMaxWidth(), singleLine = true,
                    label = { Text("备份密码（可选）") },
                    supportingText = { Text("$bytes / 256 个 UTF-8 字节") },
                    keyboardOptions = if (importing) keyboard else keyboard.copy(imeAction = ImeAction.Next),
                    keyboardActions = actions, visualTransformation = mask, isError = passwordNewline || !validLength)
                if (!validLength && !passwordNewline) Text("密码长度须为 12 至 256 个 UTF-8 字节",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                if (confirming) OutlinedTextField(again, { again = it }, Modifier.fillMaxWidth(), singleLine = true,
                    label = { Text("确认密码") }, keyboardOptions = keyboard, keyboardActions = actions,
                    visualTransformation = mask, isError = confirmationNewline || (again.isNotEmpty() && !match))
                if (passwordNewline || confirmationNewline) Text("密码不能包含换行",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                else if (!match && again.isNotEmpty()) Text("两次输入的密码不一致",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                if (!config) Surface(onClick={originals=!originals},shape=MaterialTheme.shapes.large,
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
        confirmButton = { TextButton({proceed(password,originals)}, enabled=canProceed){
            Text(if(importing) "选择文件并预览" else if(password.isEmpty()) "明文导出" else "加密导出")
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
