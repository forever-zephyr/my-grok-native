package dev.mygrok.nativeapp

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.json.JSONObject

// Retain only the report. Account names and setup status may change while editing.
internal class ImportReview(result: JSONObject) {
    val ids = result.getJSONArray("importedAccounts").let { array ->
        List(array.length()) { array.getString(it) }.toSet()
    }
    val merged = result.getString("importKind") == "config"
    val summary = result.getString("summary")
}

@Composable internal fun ImportReviewPanel(vm: Client, idle: Boolean) {
    val report = vm.importReview ?: return
    val accounts = remember(report, vm.state) {
        vm.accounts.filter { it.getString("id") in report.ids }
    }
    val pending = remember(accounts) { accounts.filter { it.accountSetupReason() != null } }
    val ready = accounts.size - pending.size
    var limit by remember(report) { mutableIntStateOf(6) }
    Text(if (report.merged) "配置已合并" else "备份已追加", style = MaterialTheme.typography.headlineSmall)
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.secondaryContainer) {
        Column(Modifier.fillMaxWidth().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("本次导入 ${report.ids.size} 个账号", style = MaterialTheme.typography.titleMedium)
            if (accounts.isNotEmpty()) {
                LinearProgressIndicator(progress = { ready.toFloat() / accounts.size }, modifier = Modifier.fillMaxWidth())
                Text("可使用 $ready · 待设置 ${pending.size}")
            }
            if (report.ids.size != accounts.size) Text("已删除 ${report.ids.size - accounts.size} 个账号")
        }
    }
    Text(report.summary, style = MaterialTheme.typography.bodyMedium)
    if (pending.isNotEmpty()) {
        Text("在本机完成设置", style = MaterialTheme.typography.titleMedium)
        Text("点选账号即可设置，返回后会更新进度。", style = MaterialTheme.typography.bodySmall)
        for (account in pending.take(limit)) key(account.getString("id")) {
            Surface(onClick = { vm.setupImportedAccount(account) }, enabled = idle,
                modifier = Modifier.fillMaxWidth(), shape = MaterialTheme.shapes.medium,
                color = MaterialTheme.colorScheme.surfaceContainerHigh) {
                Row(Modifier.padding(16.dp), verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Column(Modifier.weight(1f)) {
                        Text(account.getString("name"), style = MaterialTheme.typography.titleSmall,
                            maxLines = 2, overflow = TextOverflow.Ellipsis)
                        Text(account.getString("model"), style = MaterialTheme.typography.bodySmall,
                            maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                    Text(account.accountSetupReason().orEmpty(), color = MaterialTheme.colorScheme.primary,
                        style = MaterialTheme.typography.labelLarge)
                }
            }
        }
        if (limit < pending.size) TextButton({ limit += 12 }, enabled = idle) {
            Text("显示更多账号（还剩 ${pending.size - limit}）")
        }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(vm::finishImportReview, enabled = idle) { Text("完成") }
        if (pending.isNotEmpty()) TextButton({ vm.panel = "accounts" }, enabled = idle) { Text("稍后设置") }
    }
    if (pending.isNotEmpty()) Text("点「稍后设置」可从账号页继续查看，应用关闭后可用「待设置」筛选。",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}
