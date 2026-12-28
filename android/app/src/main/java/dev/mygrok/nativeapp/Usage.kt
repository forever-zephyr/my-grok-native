package dev.mygrok.nativeapp

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import org.json.JSONObject
import java.text.NumberFormat

@Composable private fun UsageRow(row: JSONObject, summary: Boolean) {
    val formatter = remember { NumberFormat.getIntegerInstance() }
    val replies = row.getLong("replies")
    fun metric(key: String, count: String): String {
        val known = row.getLong(count)
        if (known == 0L) return "—"
        val value = formatter.format(row.getLong(key))
        return if (known == replies) value else "$value（部分）"
    }
    val colors = MaterialTheme.colorScheme
    Surface(shape = MaterialTheme.shapes.large,
        color = if (summary) colors.primaryContainer else colors.surfaceContainer) {
        Column(Modifier.fillMaxWidth().padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            if (!summary) Text(row.getString("label"), style = MaterialTheme.typography.titleMedium)
            Text("${metric("tokens", "totals")} tokens",
                style = if (summary) MaterialTheme.typography.headlineSmall else MaterialTheme.typography.titleLarge)
            Text("输入 ${metric("prompt", "inputs")}  ·  输出 ${metric("completion", "outputs")}")
            Text("共 ${formatter.format(replies)} 条回复，${formatter.format(row.getLong("totals"))} 条有总量",
                style = MaterialTheme.typography.bodySmall)
        }
    }
}

@Composable internal fun UsagePanel(vm: Client) {
    val report = vm.usage
    val idle = vm.busy.isEmpty()
    val days = report.getInt("days")
    val daily = report.getBoolean("daily")
    val page = report.getInt("page")
    val summary = report.getJSONObject("summary")
    val name = report.getString("name")
    var confirm by remember(report) { mutableStateOf(false) }
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text("本机用量", Modifier.weight(1f), style = MaterialTheme.typography.headlineSmall)
        TextButton({ vm.panel = "accounts" }, enabled = idle) { Text("返回账号") }
    }
    if (vm.current?.optBoolean("chatgpt") == true) TextButton(vm::managePlan) { Text("在 ChatGPT 管理套餐用量 ↗") }
    Text(name, style = MaterialTheme.typography.titleMedium)
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for ((value, label) in listOf(1 to "今天", 7 to "近 7 天", 30 to "近 30 天", 0 to "全部")) {
            FilterChip(days == value, { vm.loadUsage(value, daily) }, { Text(label) }, enabled = idle)
        }
    }
    if (summary.getLong("replies") == 0L) {
        Text("这个时段还没有记录", style = MaterialTheme.typography.titleMedium)
    } else UsageRow(summary, true)
    Text("从 0.11.0 起按本机日期统计成功保存的回复。缺失值显示为 —，部分数据仅合计已知值。实际费用请以官方账单为准。",
        style = MaterialTheme.typography.bodySmall)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        FilterChip(!daily, { vm.loadUsage(days, false) }, { Text("按模型") }, enabled = idle)
        FilterChip(daily, { vm.loadUsage(days, true) }, { Text("按日期") }, enabled = idle)
    }
    for (row in report.getJSONArray("items").rows()) UsageRow(row, false)
    val more = report.getBoolean("more")
    if (more || page > 0) Row(verticalAlignment = Alignment.CenterVertically) {
        TextButton({ vm.loadUsage(days, daily, page - 1) }, enabled = idle && page > 0) { Text("上一页") }
        Text("第 ${page + 1} 页")
        TextButton({ vm.loadUsage(days, daily, page + 1) }, enabled = idle && more) { Text("下一页") }
    }
    if (summary.getLong("replies") > 0L) TextButton({ confirm = true }, enabled = idle) {
        Text("清空此账号全部统计", color = MaterialTheme.colorScheme.error)
    }
    if (confirm) AlertDialog(onDismissRequest = { confirm = false },
        title = { Text("清空全部时段的统计？") },
        text = { Text("「$name」的本机统计将永久删除。对话、单条回复的用量和官方账单不受影响。") },
        confirmButton = {
            TextButton({ confirm = false; vm.loadUsage(days, daily, clear = true) }) { Text("确认清空") }
        },
        dismissButton = { TextButton({ confirm = false }) { Text("取消") } })
}
