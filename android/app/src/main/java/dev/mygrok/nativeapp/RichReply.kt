package dev.mygrok.nativeapp

import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.withStyle
import org.json.JSONArray
import org.json.JSONObject

@Composable private fun styled(parts: JSONArray, start: Int, end: Int, body: TextStyle): AnnotatedString {
    val colors = MaterialTheme.colorScheme
    return remember(parts, start, end, body, colors) {
        buildAnnotatedString {
            for (i in start until end) {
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
}

@Composable internal fun Response(vm: Client, turn: JSONObject) {
    val body = vm.readingStyle()
    val parts = turn.optJSONArray("spans")
    if (parts == null) {
        SelectionContainer { Text(turn.getString("a"), style = body) }
        return
    }
    var start = 0
    for (i in 0..parts.length()) {
        val part = parts.optJSONArray(i)
        val kind = part?.getString(0)
        if (part != null && kind != "table" && kind != "block") continue
        if (start < i) {
            val text = styled(parts, start, i, body)
            val display = if (text.endsWith("\n")) text.subSequence(0, text.length - 1) else text
            if (display.isNotEmpty()) SelectionContainer { Text(display, style = body) }
        }
        if (part != null) key(parts, i) {
            if (kind == "table") ReplyTable(vm, part.getJSONObject(1), body)
            else ReplyCode(vm, turn.getJSONArray("blocks").getJSONObject(part.getInt(1)), body)
        }
        start = i + 1
    }
}

@Composable private fun PageBar(page: Int, count: Int, change: (Int) -> Unit) {
    if (count <= 1) return
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically) {
        TextButton({ change(page - 1) }, enabled = page > 0) { Text("上一页") }
        Text("${page + 1} / $count", style = MaterialTheme.typography.labelMedium)
        TextButton({ change(page + 1) }, enabled = page + 1 < count) { Text("下一页") }
    }
}

@Composable private fun ReplyTable(vm: Client, table: JSONObject, body: TextStyle) {
    val rows = table.getJSONArray("rows")
    val align = table.getJSONArray("align")
    val count = rows.length() - 1
    val columns = align.length()
    val colors = MaterialTheme.colorScheme
    val context = LocalContext.current
    val scroll = rememberScrollState()
    var page by rememberSaveable { mutableIntStateOf(0) }
    val firstRows = remember { BringIntoViewRequester() }
    var lastPage by remember { mutableIntStateOf(page) }
    LaunchedEffect(page) {
        // A shorter last page can leave the table above the chat viewport.
        // Only move the chat on a page change, never on initial display or restore.
        if (page != lastPage) {
            lastPage = page
            withFrameNanos { }
            firstRows.bringIntoView()
        }
    }
    val widths = remember(rows, body) {
        List(columns) { col ->
            val units = (0..count).maxOf { row ->
                rows.getJSONArray(row).getString(col).take(40).fold(0) { sum, c ->
                    sum + if (c.code > 255) 2 else 1
                }
            }
            (24f + units * body.fontSize.value * .57f).coerceIn(88f, 242f).dp
        }
    }
    Surface(shape = MaterialTheme.shapes.large, color = colors.surfaceContainer) {
        Column(Modifier.fillMaxWidth()) {
            Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
                Text("$count 行 · $columns 列" + if (scroll.canScrollForward || scroll.canScrollBackward) "  ↔" else "",
                    Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
                TextButton({ vm.copyText(context, table.getString("tsv"), "表格") }) { Text("复制表格") }
            }
            BoxWithConstraints(Modifier.fillMaxWidth()) {
                val extra = ((maxWidth - widths.fold(0.dp) { a, b -> a + b }) / columns).coerceAtLeast(0.dp)
                SelectionContainer {
                    Column(Modifier.horizontalScroll(scroll)) {
                        @Composable fun TableRow(row: Int) {
                            val background = when {
                                row == 0 -> colors.secondaryContainer
                                row % 2 == 1 -> colors.surfaceContainerLow
                                else -> colors.surfaceContainer
                            }
                            Row(Modifier.background(background)) {
                                val cells = rows.getJSONArray(row)
                                for (col in 0 until columns) {
                                    val side = when (align.getString(col)) {
                                        "center" -> TextAlign.Center
                                        "right" -> TextAlign.End
                                        else -> TextAlign.Start
                                    }
                                    Text(cells.getString(col),
                                        Modifier.width(widths[col] + extra).padding(horizontal = 10.dp, vertical = 8.dp),
                                        color = if (row == 0) colors.onSecondaryContainer else colors.onSurface,
                                        fontWeight = if (row == 0) FontWeight.SemiBold else FontWeight.Normal,
                                        textAlign = side, style = body)
                                }
                            }
                        }
                        val first = page * 10 + 1
                        Column(Modifier.bringIntoViewRequester(firstRows)) {
                            TableRow(0)
                            if (first <= count) TableRow(first)
                        }
                        for (row in first + 1..minOf(count, first + 9)) TableRow(row)
                    }
                }
            }
            PageBar(page, (count + 9) / 10) { page = it }
        }
    }
}

// Keep unusually long lines and blocks within Compose's layout limits.
private fun codeBreaks(text: String): List<Int> = buildList<Int> {
    add(0)
    var lines = 0
    for (i in text.indices) {
        if (text[i] == '\n') lines++
        if (i + 1 < text.length && (lines == 60 || i + 1 - last() >= 8192) && !text[i].isHighSurrogate()) {
            add(i + 1)
            lines = 0
        }
    }
    add(text.length)
}

@Composable private fun ReplyCode(vm: Client, block: JSONObject, body: TextStyle) {
    val raw = block.getString("text")
    val runs = block.getJSONArray("spans")
    val content = if (runs.length() == 0) remember(raw) { AnnotatedString(raw) }
        else styled(runs, 0, runs.length(), body)
    val breaks = remember(raw) { codeBreaks(raw) }
    var page by rememberSaveable { mutableIntStateOf(0) }
    var wrap by rememberSaveable { mutableStateOf(false) }
    val visible = remember(content, page) {
        val end = breaks[page + 1]
        content.subSequence(breaks[page], if (raw[end - 1] == '\n') end - 1 else end)
    }
    val forceWrap = remember(visible) { visible.text.lineSequence().any { it.length > 512 } }
    val context = LocalContext.current
    val scroll = rememberScrollState()
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainerHigh) {
        Column(Modifier.fillMaxWidth()) {
            Row(Modifier.fillMaxWidth().padding(horizontal = 10.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(block.getString("lang").ifBlank { "代码" }, Modifier.weight(1f), maxLines = 1,
                    overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge)
                TextButton({ wrap = !wrap }, enabled = !forceWrap) {
                    Text(if (forceWrap) "长行已换行" else if (wrap) "横向滚动" else "自动换行")
                }
                TextButton({ vm.copyText(context, raw, "代码") }) { Text("复制整块") }
            }
            SelectionContainer {
                val width = if (wrap || forceWrap) Modifier.fillMaxWidth() else Modifier.horizontalScroll(scroll)
                Text(visible, Modifier.padding(start = 12.dp, end = 12.dp, bottom = 12.dp).then(width),
                    style = body.copy(fontFamily = FontFamily.Monospace), softWrap = wrap || forceWrap)
            }
            PageBar(page, breaks.size - 1) { page = it }
        }
    }
}
