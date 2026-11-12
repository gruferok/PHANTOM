package app.phantom.mobile.ui.identity

import androidx.compose.foundation.layout.Column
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
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.IdentityField
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.PairListEditor
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.ConfirmDialog
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSegmented
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomType

@Composable
fun IdentityEditScreen(
    nav: NavHostController,
    deps: AppDependencies,
    id: Long,
    vm: IdentityViewModel = viewModel(factory = IdentityViewModel.factory(deps)),
) {
    var name by remember(id) { mutableStateOf("") }
    var userAgent by remember(id) { mutableStateOf(IdentityField()) }
    var hwid by remember(id) { mutableStateOf(IdentityField()) }
    var os by remember(id) { mutableStateOf(IdentityField()) }
    var osVersion by remember(id) { mutableStateOf(IdentityField()) }
    var model by remember(id) { mutableStateOf(IdentityField()) }
    var extraHeaders by remember(id) { mutableStateOf(listOf<Pair<String, String>>()) }
    var urlParams by remember(id) { mutableStateOf(listOf<Pair<String, String>>()) }
    var confirmDelete by remember { mutableStateOf(false) }

    LaunchedEffect(id) {
        if (id != 0L) {
            vm.get(id)?.let { i ->
                name = i.name
                userAgent = i.userAgent
                hwid = i.hwid
                os = i.os
                osVersion = i.osVersion
                model = i.model
                extraHeaders = i.extraHeaders.map { (it.getOrNull(0) ?: "") to (it.getOrNull(1) ?: "") }
                urlParams = i.urlParams.map { (it.getOrNull(0) ?: "") to (it.getOrNull(1) ?: "") }
            }
        }
    }

    fun draft() = IdentityEntity(
        id = id, name = name, userAgent = userAgent, hwid = hwid, os = os, osVersion = osVersion, model = model,
        extraHeaders = extraHeaders.filter { it.first.isNotBlank() }.map { listOf(it.first, it.second) },
        urlParams = urlParams.filter { it.first.isNotBlank() }.map { listOf(it.first, it.second) },
    )

    val preview = vm.preview(draft())

    PhScreen(
        title = if (id == 0L) stringResource(R.string.identity_new) else stringResource(R.string.identity_edit),
        onBack = { nav.popBackStack() },
        actions = {
            if (id != 0L) TopBarAction(icon = PhIcons.Delete, contentDescription = stringResource(R.string.identity_delete), onClick = { confirmDelete = true })
        },
        bottomBar = {
            PhButton(
                text = stringResource(R.string.identity_save),
                enabled = name.isNotBlank(),
                modifier = Modifier.fillMaxWidth(),
                onClick = { vm.save(draft()); nav.popBackStack() },
            )
        },
    ) {
        Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            Spacer(Modifier.height(8.dp))
            PhTextField(
                value = name,
                onValueChange = { name = it },
                label = stringResource(R.string.identity_field_name),
                placeholder = stringResource(R.string.identity_field_name_placeholder),
            )

            SectionHeader(text = stringResource(R.string.identity_fields_kicker), description = stringResource(R.string.identity_fields_hint))
            IdentityFieldEditor(stringResource(R.string.identity_field_ua), userAgent) { userAgent = it }
            Spacer(Modifier.height(10.dp))
            IdentityFieldEditor(stringResource(R.string.identity_field_hwid), hwid) { hwid = it }
            Spacer(Modifier.height(10.dp))
            IdentityFieldEditor(stringResource(R.string.identity_field_os), os) { os = it }
            Spacer(Modifier.height(10.dp))
            IdentityFieldEditor(stringResource(R.string.identity_field_os_version), osVersion) { osVersion = it }
            Spacer(Modifier.height(10.dp))
            IdentityFieldEditor(stringResource(R.string.identity_field_model), model) { model = it }

            PairListEditor(
                title = stringResource(R.string.identity_headers_kicker),
                description = stringResource(R.string.identity_headers_hint),
                pairs = extraHeaders,
                onChange = { extraHeaders = it },
            )
            PairListEditor(
                title = stringResource(R.string.identity_params_kicker),
                description = stringResource(R.string.identity_params_hint),
                pairs = urlParams,
                onChange = { urlParams = it },
            )

            SectionHeader(text = stringResource(R.string.identity_preview_kicker), description = stringResource(R.string.identity_preview_hint))
            PhCard {
                if (preview.isEmpty()) {
                    Text(text = stringResource(R.string.identity_preview_empty), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                } else {
                    preview.forEach { line -> Text(text = line, style = PhantomType.code, maxLines = 2) }
                }
            }
            Spacer(Modifier.height(24.dp))
        }
    }

    if (confirmDelete) {
        ConfirmDialog(
            title = stringResource(R.string.identity_delete_title),
            text = stringResource(R.string.identity_delete_text, name),
            confirmText = stringResource(R.string.common_delete),
            onConfirm = { vm.delete(id); nav.popBackStack() },
            onDismiss = { confirmDelete = false },
        )
    }
}

/** One header the subscription request carries: send the device's own value, don't send it, or a
 * custom one — a three-way segmented choice plus a text field that appears only for "своё". */
@Composable
private fun IdentityFieldEditor(label: String, field: IdentityField, onChange: (IdentityField) -> Unit) {
    PhCard {
        Text(text = label, style = MaterialTheme.typography.titleSmall)
        Spacer(Modifier.height(8.dp))
        PhSegmented(
            choices = listOf(
                Choice(FieldMode.INHERIT, stringResource(R.string.identity_mode_inherit)),
                Choice(FieldMode.OMIT, stringResource(R.string.identity_mode_omit)),
                Choice(FieldMode.CUSTOM, stringResource(R.string.identity_mode_custom)),
            ),
            selected = field.mode,
            onSelect = { onChange(field.copy(mode = it)) },
        )
        if (field.mode == FieldMode.CUSTOM) {
            Spacer(Modifier.height(8.dp))
            PhTextField(value = field.value, onValueChange = { onChange(field.copy(value = it)) }, label = stringResource(R.string.identity_custom_value))
        }
    }
}
