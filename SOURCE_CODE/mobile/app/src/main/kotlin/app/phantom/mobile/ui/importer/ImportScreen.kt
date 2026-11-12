package app.phantom.mobile.ui.importer

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.config.io.readBytesLimited
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.IconTile
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.sub.bundle.MAX_BUNDLE_JSON_BYTES
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** "Импорт" (spec 9.1, spec 10 p.8): clipboard, a file (SAF), a QR code, or an incoming
 * `VIEW`/`SEND` intent [pendingText] MainActivity already extracted. Every path funnels into
 * [ImportViewModel.onText], which classifies and previews before anything is written; every call
 * site here navigates to [Routes.IMPORT_PREVIEW] itself, from `onText`'s completion callback —
 * see that function's doc for why this screen never reacts to [ImportViewModel.state] on its own. */
@Composable
fun ImportScreen(
    nav: NavHostController,
    deps: AppDependencies,
    pendingText: String?,
    onPendingConsumed: () -> Unit,
    vm: ImportViewModel = viewModel(factory = ImportViewModel.factory(deps)),
) {
    val clipboard = LocalClipboardManager.current
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val showMessage = LocalShowMessage.current
    var qrOpen by remember { mutableStateOf(false) }
    var qrTooLarge by remember { mutableStateOf(false) }
    val msgClipboardEmpty = stringResource(R.string.import_clipboard_empty)
    val msgCameraDenied = stringResource(R.string.import_camera_denied)

    val goToPreview = { nav.navigate(Routes.IMPORT_PREVIEW) }

    LaunchedEffect(pendingText) {
        if (pendingText != null) {
            vm.onText(pendingText, onClassified = goToPreview)
            onPendingConsumed()
        }
    }

    val cameraPermission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (granted) qrOpen = true else showMessage(msgCameraDenied)
    }
    val openFile = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            scope.launch {
                // Off the main thread (review finding): a large *.phantom file or a slow content
                // provider (a cloud-backed picker) would otherwise block the frame this runs on.
                val text = withContext(Dispatchers.IO) {
                    runCatching {
                        context.contentResolver.openInputStream(uri)?.use { input ->
                            input.readBytesLimited(MAX_BUNDLE_JSON_BYTES).toString(Charsets.UTF_8)
                        }
                    }.getOrNull()
                }
                text?.let { t -> vm.onText(t, onClassified = goToPreview) }
            }
        }
    }

    PhScreen(title = stringResource(R.string.import_title), onBack = { nav.popBackStack() }) {
        Column(
            modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text(
                text = stringResource(R.string.import_intro),
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(vertical = 4.dp),
            )
            ImportOption(
                icon = PhIcons.Paste,
                title = stringResource(R.string.import_from_clipboard),
                description = stringResource(R.string.import_from_clipboard_hint),
                onClick = {
                    val text = clipboard.getText()?.text
                    if (text.isNullOrBlank()) showMessage(msgClipboardEmpty) else vm.onText(text, onClassified = goToPreview)
                },
            )
            ImportOption(
                icon = PhIcons.QrScan,
                title = stringResource(R.string.import_from_qr),
                description = stringResource(R.string.import_from_qr_hint),
                onClick = { cameraPermission.launch(android.Manifest.permission.CAMERA) },
            )
            ImportOption(
                icon = PhIcons.UploadFile,
                title = stringResource(R.string.import_from_file),
                description = stringResource(R.string.import_from_file_hint),
                onClick = { openFile.launch(arrayOf("*/*")) },
            )
            if (qrTooLarge) {
                InfoBanner(text = stringResource(R.string.import_qr_too_large), tone = BannerTone.WARNING)
            }
            Spacer(Modifier.height(8.dp))
            InfoBanner(text = stringResource(R.string.import_what_hint))
            Spacer(Modifier.height(16.dp))
        }
    }

    if (qrOpen) {
        QrScanner(
            onDismiss = { qrOpen = false },
            onDecoded = { text ->
                qrOpen = false
                if (vm.tooLargeForQr(text)) {
                    qrTooLarge = true
                } else {
                    qrTooLarge = false
                    vm.onText(text, onClassified = goToPreview)
                }
            },
        )
    }
}

@Composable
private fun ImportOption(icon: ImageVector, title: String, description: String, onClick: () -> Unit) {
    PhCard(onClick = onClick) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            IconTile(icon = icon, size = 48)
            Column(modifier = Modifier.weight(1f)) {
                Text(text = title, style = MaterialTheme.typography.titleMedium)
                Text(text = description, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            ChevronIcon()
        }
    }
}
