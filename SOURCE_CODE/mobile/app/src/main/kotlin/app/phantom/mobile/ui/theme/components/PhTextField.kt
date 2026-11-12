package app.phantom.mobile.ui.theme

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation

/**
 * Поле ввода PHANTOM (Material 3 outlined): подпись над текстом, подсказка под полем ([supportingText]),
 * ошибка красным ([error] перекрывает подсказку). [keyboardType] подбирает клавиатуру — цифровую для
 * чисел, URL для адресов, — чтобы пользователю не приходилось переключать раскладку.
 */
@Composable
fun PhTextField(
    value: String,
    onValueChange: (String) -> Unit,
    label: String,
    modifier: Modifier = Modifier,
    placeholder: String = "",
    secret: Boolean = false,
    supportingText: String? = null,
    error: String? = null,
    keyboardType: KeyboardType = KeyboardType.Text,
    singleLine: Boolean = true,
    minLines: Int = 1,
    textStyle: TextStyle = MaterialTheme.typography.bodyLarge,
    enabled: Boolean = true,
    trailingIcon: (@Composable () -> Unit)? = null,
) {
    val hint = error ?: supportingText
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        modifier = modifier.fillMaxWidth(),
        enabled = enabled,
        label = { Text(label, maxLines = 1) },
        placeholder = if (placeholder.isNotEmpty()) ({ Text(placeholder, maxLines = 1) }) else null,
        supportingText = if (hint != null) ({ Text(hint) }) else null,
        isError = error != null,
        singleLine = singleLine,
        minLines = if (singleLine) 1 else minLines,
        maxLines = if (singleLine) 1 else 8,
        textStyle = textStyle,
        trailingIcon = trailingIcon,
        shape = MaterialTheme.shapes.small,
        visualTransformation = if (secret) PasswordVisualTransformation() else VisualTransformation.None,
        keyboardOptions = KeyboardOptions(keyboardType = if (secret) KeyboardType.Password else keyboardType),
        colors = OutlinedTextFieldDefaults.colors(
            unfocusedBorderColor = PhantomColors.Border,
            unfocusedContainerColor = PhantomColors.Deep,
            focusedContainerColor = PhantomColors.Deep,
            disabledContainerColor = PhantomColors.Deep,
            errorContainerColor = PhantomColors.Deep,
        ),
    )
}
