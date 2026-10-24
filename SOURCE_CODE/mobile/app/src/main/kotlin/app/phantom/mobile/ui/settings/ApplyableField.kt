package app.phantom.mobile.ui.settings

import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import app.phantom.mobile.R
import app.phantom.mobile.ui.theme.PhTextField

/**
 * A field that commits on an explicit "Применить", not on every keystroke — for a setting whose
 * commit is expensive (remote DNS / MTU restart the VPN's core while it runs, spec 5.1/10 p.8).
 * [onApply] is called only when the button is pressed, never from `onValueChange`; [isValid]
 * gates both the button (disabled on invalid or unchanged input) and an inline error under the field.
 */
@Composable
fun ApplyableField(
    label: String,
    committed: String,
    onApply: (String) -> Unit,
    placeholder: String = "",
    digitsOnly: Boolean = false,
    isValid: (String) -> Boolean = { true },
    supportingText: String? = null,
) {
    // Keyed on `committed`: a successful apply (or an external change) re-syncs the draft to
    // what's now saved; typing in between never touches `committed` and so never re-keys this.
    var draft by remember(committed) { mutableStateOf(committed) }
    val valid = isValid(draft)

    PhTextField(
        value = draft,
        onValueChange = { v -> draft = if (digitsOnly) v.filter { it.isDigit() } else v },
        label = label,
        placeholder = placeholder,
        supportingText = supportingText,
        error = if (!valid && draft.isNotEmpty()) stringResource(R.string.settings_invalid_value) else null,
        keyboardType = if (digitsOnly) KeyboardType.Number else KeyboardType.Uri,
        trailingIcon = {
            TextButton(enabled = valid && draft != committed, onClick = { onApply(draft) }) {
                Text(stringResource(R.string.settings_apply))
            }
        },
    )
}
