package app.phantom.mobile.ui.log

import android.content.Intent
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSegmented
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.PhantomType
import app.phantom.service.log.LogExporter
import java.io.File

private enum class LogTab { EVENTS, CORE }

/** Events / core log tabs + share (spec 11). Every line already went through [Redactor] when it
 * was written or appended — this screen just displays and re-shares it, it does not redact
 * anything itself (that already happened at write time and again at zip time). Lines are
 * selectable, so a single one can be copied without exporting the whole archive. */
@Composable
fun LogScreen(nav: NavHostController, deps: AppDependencies) {
    var tab by remember { mutableStateOf(LogTab.EVENTS) }
    val context = LocalContext.current

    PhScreen(
        title = stringResource(R.string.log_title),
        onBack = { nav.popBackStack() },
        actions = {
            TopBarAction(
                icon = PhIcons.Share,
                contentDescription = stringResource(R.string.log_share),
                onClick = {
                    val uri = LogExporter.zip(context, deps.runtime.coreLog)
                    val intent = Intent(Intent.ACTION_SEND).apply {
                        type = "application/zip"
                        putExtra(Intent.EXTRA_STREAM, uri)
                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                    context.startActivity(Intent.createChooser(intent, context.getString(R.string.log_share)))
                },
            )
        },
    ) {
        PhSegmented(
            choices = listOf(Choice(LogTab.EVENTS, stringResource(R.string.log_tab_events)), Choice(LogTab.CORE, stringResource(R.string.log_tab_core))),
            selected = tab,
            onSelect = { tab = it },
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
        )
        Text(
            text = if (tab == LogTab.EVENTS) stringResource(R.string.log_tab_events_hint) else stringResource(R.string.log_tab_core_hint),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
        )

        val lines: List<String> = if (tab == LogTab.EVENTS) {
            val state by produceState(initialValue = emptyList(), tab) { value = readEventLog(context.filesDir) }
            state
        } else {
            deps.runtime.coreLog.snapshot()
        }

        if (lines.isEmpty()) {
            EmptyState(icon = PhIcons.Article, title = stringResource(R.string.log_empty), message = stringResource(R.string.log_empty_hint))
        } else {
            SelectionContainer(modifier = Modifier.weight(1f)) {
                LazyColumn(
                    modifier = Modifier.fillMaxWidth(),
                    contentPadding = PaddingValues(horizontal = 16.dp, vertical = 8.dp),
                ) {
                    items(lines) { line ->
                        Text(text = line, style = PhantomType.code, color = lineColor(line), modifier = Modifier.padding(vertical = 2.dp))
                    }
                }
            }
        }
    }
}

/** Errors and warnings stand out in a long log; everything else stays neutral. */
private fun lineColor(line: String) = when {
    line.contains("error", ignoreCase = true) || line.contains("fatal", ignoreCase = true) -> PhantomColors.Red
    line.contains("warn", ignoreCase = true) -> PhantomColors.Yellow
    else -> PhantomColors.Gray
}

private fun readEventLog(filesDir: File): List<String> {
    val dir = File(filesDir, "logs")
    val files = dir.listFiles { f -> f.isFile && f.name.startsWith("events.log") }?.sortedBy { it.name } ?: emptyList()
    return files.flatMap { it.readLines() }
}
