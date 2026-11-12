package app.phantom.mobile.ui.theme

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.SectionHeader

/** Тестовое имя, стресс-тест переполнения — карточка не должна расти по нему (см. constraints). */
private val LongServerName = "▮".repeat(4000)

/**
 * Витрина компонентов темы: показывает все компоненты во всех состояниях.
 * Только debug. Используется [app.phantom.mobile.ui.theme.ThemeGalleryTest]
 * и для согласования внешнего вида с пользователем перед экранными задачами.
 */
@Composable
fun ThemeGallery() {
    PhantomTheme {
        Surface(color = PhantomColors.Void) {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .verticalScroll(rememberScrollState())
                    .padding(16.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(text = stringResource(R.string.app_name), style = PhantomType.wordmark)
                ColorsSection()
                TypographySection()
                ButtonsSection()
                CardsSection()
                ListSection()
                FieldsSection()
                ChoiceSection()
                BadgesSection()
                BannersSection()
                ConnectButtonSection()
                SheetSection()
                EmptyStateSection()
            }
        }
    }
}

@Composable
private fun ColorsSection() {
    SectionHeader(stringResource(R.string.gallery_section_colors))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        PhantomColors.all.forEach { color ->
            Box(Modifier.size(40.dp).clip(RoundedCornerShape(10.dp)).background(color))
        }
    }
}

@Composable
private fun TypographySection() {
    SectionHeader(stringResource(R.string.gallery_section_typography))
    Text(text = stringResource(R.string.gallery_typography_headline), style = MaterialTheme.typography.headlineSmall)
    Text(text = stringResource(R.string.gallery_typography_title), style = MaterialTheme.typography.titleMedium)
    Text(text = stringResource(R.string.gallery_typography_body), style = MaterialTheme.typography.bodyLarge)
    Text(text = stringResource(R.string.gallery_typography_caption), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Text(text = "vless://00000000-0000-0000-0000-000000000000@example.com:443", style = PhantomType.code)
}

@Composable
private fun ButtonsSection() {
    SectionHeader(stringResource(R.string.gallery_section_buttons))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        PhButton(text = stringResource(R.string.gallery_button_primary), onClick = {}, kind = PhButtonKind.Primary)
        PhButton(text = stringResource(R.string.gallery_button_tonal), onClick = {}, kind = PhButtonKind.Tonal, icon = PhIcons.Play)
        PhButton(text = stringResource(R.string.gallery_button_outlined), onClick = {}, kind = PhButtonKind.Outlined)
        PhButton(text = stringResource(R.string.gallery_button_text), onClick = {}, kind = PhButtonKind.Text)
        PhButton(text = stringResource(R.string.gallery_button_danger), onClick = {}, kind = PhButtonKind.Danger, icon = PhIcons.Delete)
        PhButton(text = stringResource(R.string.gallery_button_disabled), onClick = {}, enabled = false)
    }
}

@Composable
private fun CardsSection() {
    SectionHeader(stringResource(R.string.gallery_section_cards))
    Box(modifier = Modifier.fillMaxWidth().testTag("gallery-card-short")) {
        PhCard(onClick = {}) {
            Text(text = stringResource(R.string.gallery_card_short_name), style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
    Box(modifier = Modifier.fillMaxWidth().padding(top = 8.dp).testTag("gallery-card-long")) {
        PhCard(onClick = {}, selected = true) {
            Text(text = LongServerName, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun ListSection() {
    var on by remember { mutableStateOf(true) }
    SectionHeader(stringResource(R.string.gallery_section_list))
    PhListGroup {
        PhListItem(title = stringResource(R.string.gallery_list_title), subtitle = stringResource(R.string.gallery_list_subtitle), icon = PhIcons.Subscriptions, onClick = {}, trailing = { ChevronIcon() })
        SwitchRow(title = stringResource(R.string.gallery_list_switch), checked = on, onCheckedChange = { on = it })
        CheckRow(title = stringResource(R.string.gallery_list_check), checked = on, onCheckedChange = { on = it })
    }
}

@Composable
private fun FieldsSection() {
    var text by remember { mutableStateOf("") }
    var secret by remember { mutableStateOf("") }
    SectionHeader(stringResource(R.string.gallery_section_fields))
    PhTextField(
        value = text,
        onValueChange = { text = it },
        label = stringResource(R.string.gallery_field_label),
        placeholder = stringResource(R.string.gallery_field_placeholder),
        supportingText = stringResource(R.string.gallery_field_hint),
    )
    PhTextField(value = secret, onValueChange = { secret = it }, label = stringResource(R.string.gallery_field_secret_label), secret = true)
    PhTextField(value = "999999", onValueChange = {}, label = "MTU", error = stringResource(R.string.gallery_field_error))
}

@Composable
private fun ChoiceSection() {
    var seg by remember { mutableStateOf(0) }
    var chip by remember { mutableStateOf(1) }
    SectionHeader(stringResource(R.string.gallery_section_choice))
    PhSegmented(choices = listOf(Choice(0, "GET"), Choice(1, "POST")), selected = seg, onSelect = { seg = it })
    PhChoiceChips(
        choices = listOf(Choice(0, "Работает"), Choice(1, "Блок в регионе"), Choice(2, "Недоступен")),
        isSelected = { it == chip },
        onClick = { chip = it },
    )
}

@Composable
private fun BadgesSection() {
    SectionHeader(stringResource(R.string.gallery_section_badges))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BadgeTone.entries.forEach { tone -> PhBadge(text = tone.name.lowercase(), tone = tone) }
    }
}

@Composable
private fun BannersSection() {
    SectionHeader(stringResource(R.string.gallery_section_banners))
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BannerTone.entries.forEach { tone -> InfoBanner(text = stringResource(R.string.gallery_banner_text), tone = tone) }
    }
}

@Composable
private fun ConnectButtonSection() {
    SectionHeader(stringResource(R.string.gallery_section_connect))
    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
        ConnectVisual.entries.take(2).forEach { PhConnectButton(state = it, onClick = {}, description = it.name, modifier = Modifier.size(160.dp)) }
    }
    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
        ConnectVisual.entries.drop(2).forEach { PhConnectButton(state = it, onClick = {}, description = it.name, modifier = Modifier.size(160.dp)) }
    }
}

@Composable
private fun SheetSection() {
    var open by remember { mutableStateOf(false) }
    SectionHeader(stringResource(R.string.gallery_section_sheet))
    PhButton(text = stringResource(R.string.gallery_sheet_open), onClick = { open = true }, kind = PhButtonKind.Tonal)
    if (open) {
        PhSheet(onDismiss = { open = false }, title = stringResource(R.string.gallery_sheet_title), subtitle = stringResource(R.string.gallery_sheet_body)) {
            SheetOption(text = stringResource(R.string.gallery_list_title), icon = PhIcons.Ping, onClick = {})
            SheetOption(text = stringResource(R.string.gallery_list_check), selected = true, onClick = {})
            SheetOption(text = stringResource(R.string.gallery_button_danger), icon = PhIcons.Delete, destructive = true, onClick = {})
            SheetOption(text = stringResource(R.string.gallery_sheet_close), icon = PhIcons.Close, onClick = { open = false })
        }
    }
}

@Composable
private fun EmptyStateSection() {
    SectionHeader(stringResource(R.string.gallery_section_empty))
    EmptyState(
        icon = PhIcons.Servers,
        title = stringResource(R.string.gallery_empty_title),
        message = stringResource(R.string.gallery_empty_text),
        actionText = stringResource(R.string.gallery_button_primary),
        onAction = {},
    )
}
