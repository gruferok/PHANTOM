package app.phantom.mobile.ui.subs

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.common.formatBytes
import app.phantom.mobile.ui.common.formatDate
import app.phantom.mobile.ui.common.urlHost
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.ConfirmDialog
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhChoiceChips
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.PhantomType
import app.phantom.mobile.ui.theme.SheetOption

/** Auto-update presets offered as one-tap chips; anything else is typed under "Своё". */
private val UpdatePresets = listOf(0, 6, 12, 24)
private const val CUSTOM = -1

@Composable
fun SubscriptionEditScreen(
    nav: NavHostController,
    deps: AppDependencies,
    id: Long,
    vm: SubscriptionsViewModel = viewModel(factory = SubscriptionsViewModel.factory(deps)),
) {
    val identities by vm.identitiesList.collectAsStateWithLifecycle()
    val clipboard = LocalClipboardManager.current

    var loaded by remember(id) { mutableStateOf<SubscriptionEntity?>(null) }
    var name by remember(id) { mutableStateOf("") }
    var url by remember(id) { mutableStateOf("") }
    var identityId by remember(id) { mutableStateOf<Long?>(null) }
    var autoUpdateHours by remember(id) { mutableStateOf("12") }
    var customHours by remember(id) { mutableStateOf(false) }
    var identityPickerOpen by remember { mutableStateOf(false) }
    var unparsedSheetOpen by remember { mutableStateOf(false) }
    var confirmDelete by remember { mutableStateOf(false) }

    LaunchedEffect(id) {
        if (id != 0L) {
            vm.get(id)?.let { sub ->
                loaded = sub
                name = sub.name
                url = sub.url
                identityId = sub.identityId
                autoUpdateHours = sub.autoUpdateHours.toString()
                customHours = sub.autoUpdateHours !in UpdatePresets
            }
        }
    }

    val hours = autoUpdateHours.toIntOrNull() ?: 0
    val canSave = url.isNotBlank()

    PhScreen(
        title = if (id == 0L) stringResource(R.string.subs_edit_new) else stringResource(R.string.subs_edit_title),
        onBack = { nav.popBackStack() },
        actions = {
            if (id != 0L) TopBarAction(icon = PhIcons.Delete, contentDescription = stringResource(R.string.subs_delete), onClick = { confirmDelete = true })
        },
        bottomBar = {
            PhButton(
                text = stringResource(R.string.subs_save),
                enabled = canSave,
                modifier = Modifier.fillMaxWidth(),
                onClick = {
                    val finalName = name.ifBlank { urlHost(url) }
                    if (id == 0L) {
                        vm.add(finalName, url.trim(), identityId, hours)
                    } else {
                        vm.save((loaded ?: SubscriptionEntity(id = id, name = finalName, url = url)).copy(name = finalName, url = url.trim(), identityId = identityId, autoUpdateHours = hours))
                    }
                    nav.popBackStack()
                },
            )
        },
    ) {
        Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            Spacer(Modifier.height(8.dp))
            PhTextField(
                value = url,
                onValueChange = { url = it },
                label = stringResource(R.string.subs_field_url),
                placeholder = "https://…",
                supportingText = stringResource(R.string.subs_field_url_hint),
                keyboardType = KeyboardType.Uri,
                trailingIcon = {
                    IconButton(onClick = { clipboard.getText()?.text?.let { url = it.trim() } }) {
                        Icon(PhIcons.Paste, contentDescription = stringResource(R.string.subs_paste))
                    }
                },
            )
            Spacer(Modifier.height(8.dp))
            PhTextField(
                value = name,
                onValueChange = { name = it },
                label = stringResource(R.string.subs_field_name),
                supportingText = stringResource(R.string.subs_field_name_hint),
            )

            SectionHeader(text = stringResource(R.string.subs_field_auto_hours), description = stringResource(R.string.subs_auto_hint))
            val presetChoices = UpdatePresets.map { h ->
                Choice(h, if (h == 0) stringResource(R.string.subs_auto_off_short) else stringResource(R.string.subs_auto_hours_short, h))
            } + Choice(CUSTOM, stringResource(R.string.subs_auto_custom))
            PhChoiceChips(
                choices = presetChoices,
                isSelected = { v -> if (v == CUSTOM) customHours else !customHours && v == hours },
                onClick = { v ->
                    if (v == CUSTOM) {
                        customHours = true
                    } else {
                        customHours = false
                        autoUpdateHours = v.toString()
                    }
                },
            )
            if (customHours) {
                Spacer(Modifier.height(8.dp))
                PhTextField(
                    value = autoUpdateHours,
                    onValueChange = { v -> if (v.all { it.isDigit() }) autoUpdateHours = v },
                    label = stringResource(R.string.subs_field_hours),
                    placeholder = "0",
                    keyboardType = KeyboardType.Number,
                    supportingText = stringResource(R.string.subs_field_hours_hint),
                )
            }

            SectionHeader(text = stringResource(R.string.subs_field_identity), description = stringResource(R.string.subs_identity_hint))
            PhListGroup {
                PhListItem(
                    title = identities.firstOrNull { it.id == identityId }?.name ?: stringResource(R.string.subs_identity_none),
                    icon = PhIcons.Fingerprint,
                    onClick = { identityPickerOpen = true },
                    trailing = { ChevronIcon() },
                )
            }

            loaded?.let { sub ->
                SectionHeader(text = stringResource(R.string.subs_status_kicker))
                sub.lastUpdateError?.let {
                    InfoBanner(text = it, tone = BannerTone.ERROR, maxLines = 4)
                    Spacer(Modifier.height(8.dp))
                }
                PhListGroup {
                    if (sub.total > 0) {
                        PhListItem(
                            title = stringResource(R.string.subs_traffic, formatBytes(sub.download + sub.upload), formatBytes(sub.total)),
                            subtitle = stringResource(R.string.subs_traffic_label),
                            icon = PhIcons.Download,
                        )
                    }
                    if (sub.expire > 0) {
                        PhListItem(
                            title = formatDate(sub.expire),
                            subtitle = stringResource(R.string.subs_expire_label),
                            icon = PhIcons.Schedule,
                        )
                    }
                    if (sub.unparsedCount > 0) {
                        PhListItem(
                            title = stringResource(R.string.subs_unparsed_count, sub.unparsedCount),
                            subtitle = stringResource(R.string.subs_unparsed_hint),
                            icon = PhIcons.Warning,
                            iconTint = PhantomColors.Yellow,
                            onClick = { unparsedSheetOpen = true },
                            trailing = { ChevronIcon() },
                        )
                    }
                    if (sub.total <= 0 && sub.expire <= 0 && sub.unparsedCount <= 0) {
                        PhListItem(title = stringResource(R.string.subs_status_ok), icon = PhIcons.CheckCircle, iconTint = PhantomColors.GreenLive)
                    }
                }
            }
            Spacer(Modifier.height(24.dp))
        }
    }

    if (identityPickerOpen) {
        PhSheet(onDismiss = { identityPickerOpen = false }, title = stringResource(R.string.subs_field_identity)) {
            SheetOption(
                text = stringResource(R.string.subs_identity_none),
                subtitle = stringResource(R.string.subs_identity_none_hint),
                selected = identityId == null,
                onClick = { identityId = null; identityPickerOpen = false },
            )
            identities.forEach { identity ->
                SheetOption(text = identity.name, selected = identityId == identity.id, onClick = { identityId = identity.id; identityPickerOpen = false })
            }
        }
    }

    if (unparsedSheetOpen) {
        PhSheet(
            onDismiss = { unparsedSheetOpen = false },
            title = stringResource(R.string.subs_unparsed_title),
            subtitle = stringResource(R.string.subs_unparsed_hint),
        ) {
            Column(modifier = Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 24.dp)) {
                loaded?.unparsedSample?.forEach { link ->
                    Text(text = link, style = PhantomType.code, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2)
                    Spacer(Modifier.height(8.dp))
                }
            }
        }
    }

    if (confirmDelete) {
        ConfirmDialog(
            title = stringResource(R.string.subs_delete_title),
            text = stringResource(R.string.subs_delete_text, name),
            confirmText = stringResource(R.string.common_delete),
            onConfirm = { vm.delete(id); nav.popBackStack() },
            onDismiss = { confirmDelete = false },
        )
    }
}
