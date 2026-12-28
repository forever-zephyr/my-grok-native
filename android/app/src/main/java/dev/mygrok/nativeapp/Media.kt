package dev.mygrok.nativeapp

import android.app.Activity
import android.content.ContentResolver
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.speech.RecognizerIntent
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject
import java.io.ByteArrayOutputStream

class Pick(val name: String, val data: ByteArray)

internal fun readPicks(resolver: ContentResolver, uris: List<Uri>, current: List<Pick>): List<Pick> {
    require(uris.size + current.size <= 4)
    var left = 8 * 1024 * 1024 - current.sumOf { it.data.size }
    return current + uris.map { uri ->
        require(uri.scheme == ContentResolver.SCHEME_CONTENT)
        val name = resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
            if (it.moveToFirst()) it.getString(0) else null
        } ?: error("name")
        val buffer = ByteArrayOutputStream()
        checkNotNull(resolver.openInputStream(uri)).use { stream ->
            val block = ByteArray(32768)
            while (true) {
                val n = stream.read(block)
                if (n < 0) break
                left -= n
                require(left >= 0)
                buffer.write(block, 0, n)
            }
        }
        require(buffer.size() > 0)
        Pick(name,buffer.toByteArray())
    }
}

class Reader(private val context: Context, private val report: (String) -> Unit) {
    private var engine: TextToSpeech? = null
    private val handler = Handler(Looper.getMainLooper())
    private var serial = 0
    var reading by mutableStateOf("")
        private set

    fun stop() {
        serial++
        reading = ""
        engine?.stop()
        engine?.shutdown()
        engine = null
    }

    fun toggle(turn: JSONObject) {
        val id = turn.getString("id")
        val same = id == reading
        stop()
        if (same) return
        reading = id
        val ticket = serial
        val text = turn.getString("a")
        fun finish(error: Boolean) {
            handler.post {
                if (ticket == serial) {
                    stop()
                    if (error) report("系统语音服务不可用，请检查朗读引擎和语言包")
                }
            }
        }
        try {
            engine = TextToSpeech(context) { status ->
                handler.post {
                    if (ticket != serial) return@post
                    val tts = engine
                    if (status != TextToSpeech.SUCCESS || tts == null) {
                        finish(true)
                        return@post
                    }
                    tts.setOnUtteranceProgressListener(object: UtteranceProgressListener() {
                        override fun onStart(utteranceId: String?) {}
                        override fun onDone(utteranceId: String?) { if(utteranceId == "last") finish(false) }
                        override fun onError(utteranceId: String?) = finish(true)
                    })
                    var start = 0
                    while (start < text.length) {
                        var end = minOf(text.length, start + minOf(3500, TextToSpeech.getMaxSpeechInputLength()))
                        if (end < text.length && text[end-1].isHighSurrogate()) end--
                        val tag = if(end == text.length) "last" else start.toString()
                        if (tts.speak(text.substring(start,end),TextToSpeech.QUEUE_ADD,null,tag) == TextToSpeech.ERROR) {
                            finish(true)
                            break
                        }
                        start = end
                    }
                }
            }
        } catch (_: Exception) { finish(true) }
    }
}

internal val toolLabels = linkedMapOf("web_search" to "网页搜索", "x_search" to "X 搜索", "code_interpreter" to "代码解释器")

@Composable internal fun ComposerTools(vm: Client) {
    val idle = vm.busy.isEmpty()
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty() && vm.acceptPicker()) vm.attach(uris)
    }
    val dictate = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.resultCode == Activity.RESULT_OK && vm.acceptPicker()) {
            val text = result.data?.getStringArrayListExtra(RecognizerIntent.EXTRA_RESULTS)?.firstOrNull()
            if (!text.isNullOrBlank()) vm.draft += (if (vm.draft.isBlank()) "" else " ") + text
        }
    }
    if (vm.files.isNotEmpty()) Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement=Arrangement.spacedBy(8.dp)) {
        vm.files.forEach { file ->
            val picture = pictureMime(file.name) != null
            InputChip(selected=true, onClick={
                if (picture) vm.preview = PictureRequest(file.name, pick = file)
                else vm.files = vm.files - file
            }, enabled=idle, label={
                Text(if (picture) "预览 · ${file.name}" else "${file.name}  ×",
                    Modifier.widthIn(max=210.dp), maxLines=1, overflow=TextOverflow.Ellipsis)
            })
        }
    }
    Row(Modifier.horizontalScroll(rememberScrollState()), verticalAlignment=Alignment.CenterVertically,
        horizontalArrangement=Arrangement.spacedBy(6.dp)) {
        AssistChip({
            vm.markPicker()
            try { pick.launch(arrayOf("*/*")) } catch (_: Exception) { vm.error="设备没有可用的文档选择器" }
        }, {Text(if(vm.files.isEmpty()) "＋ 附件" else "附件 ${vm.files.size}/4")}, enabled=idle && vm.files.size<4)
        AssistChip({
            vm.reader.stop()
            vm.markPicker()
            try {
                dictate.launch(Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH)
                    .putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
                    .putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, true)
                    .putExtra(RecognizerIntent.EXTRA_PROMPT, "识别结果只填入草稿"))
            } catch (_: Exception) { vm.error="没有可用的系统听写服务，可使用键盘语音输入" }
        }, {Text("听写")},enabled=idle)
        FilterChip(vm.tools.isNotEmpty(),{vm.panel="tools"},{
            Text(if(vm.tools.isEmpty()) "联网与工具" else vm.tools.joinToString(" · "){ toolLabels[it].orEmpty() })
        },enabled=idle)
        if(vm.reader.reading.isNotEmpty()) TextButton(vm.reader::stop){Text("停止朗读")}
    }
}

@Composable internal fun ToolSheet(vm: Client) {
    Text("本次请求使用的工具",style=MaterialTheme.typography.headlineSmall)
    Text("由 Grok 服务端运行，可能额外计费。成功发送后自动关闭。")
    toolLabels.forEach { (id,label) ->
        val selected = id in vm.tools
        Surface(onClick={ vm.tools = if(selected) vm.tools-id else vm.tools+id },
            color=MaterialTheme.colorScheme.surfaceContainerHigh, shape=MaterialTheme.shapes.large) {
            Row(Modifier.fillMaxWidth().padding(14.dp),verticalAlignment=Alignment.CenterVertically) {
                Text(label, Modifier.weight(1f))
                Checkbox(selected, onCheckedChange=null)
            }
        }
    }
    Text("每次最多 4 个附件，共 8 MiB。支持图片、PDF、Office Open XML 和 UTF-8 文本。文件仅在点击发送后传给服务商。")
    Button({vm.panel=""},Modifier.fillMaxWidth()){Text("完成")}
}

@Composable internal fun ResponseDetails(info: JSONObject) {
    var open by remember(info) { mutableStateOf(false) }
    val sources = info.optJSONArray("sources")
    val usage = info.optJSONObject("usage")
    val tools = info.optJSONArray("tools")
    val summary = buildList {
        if (tools != null) for (i in 0 until tools.length()) toolLabels[tools.getString(i)]?.let { add(it) }
        if (usage?.has("total_tokens") == true) add("${usage.getLong("total_tokens")} tokens")
        else if (usage != null) add("查看用量")
        if (sources != null) add("${sources.length()} 个来源")
    }
    if (summary.isNotEmpty()) {
        TextButton({open = !open}) {Text(summary.joinToString(" · ") + if(open) "  ▴" else "  ▾")}
        if(open) SelectionContainer {
            Column(verticalArrangement=Arrangement.spacedBy(8.dp)) {
                if(usage != null) Text("输入 ${usage.optString("input_tokens","–")} · 输出 ${usage.optString("output_tokens","–")} · 工具调用 ${usage.optString("num_server_side_tools_used","–")}")
                if(sources != null) for(i in 0 until sources.length()) {
                    val s = sources.getJSONObject(i)
                    Text("${i+1}. ${s.optString("title")}\n${s.getString("url")}",color=MaterialTheme.colorScheme.primary)
                }
            }
        }
    }
}
