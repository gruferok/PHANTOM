package app.phantom.mobile.ui.common

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import app.phantom.mobile.R
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomColors

/** Editable name/value pairs — headers, URL params. Shared by the identity editor (spec 10 p.4) and
 * the check editor (spec 8). Each pair is one row: name, value, and a trash icon to remove it. */
@Composable
fun PairListEditor(title: String, pairs: List<Pair<String, String>>, onChange: (List<Pair<String, String>>) -> Unit, description: String? = null) {
    Column {
        SectionHeader(text = title, description = description)
        pairs.forEachIndexed { index, (k, v) ->
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                PhTextField(
                    value = k,
                    onValueChange = { newK -> onChange(pairs.replaceAt(index, newK to v)) },
                    label = stringResource(R.string.pair_name),
                    modifier = Modifier.weight(1f),
                )
                PhTextField(
                    value = v,
                    onValueChange = { newV -> onChange(pairs.replaceAt(index, k to newV)) },
                    label = stringResource(R.string.pair_value),
                    modifier = Modifier.weight(1.4f),
                )
                IconButton(onClick = { onChange(pairs.filterIndexed { i, _ -> i != index }) }) {
                    Icon(PhIcons.Delete, contentDescription = stringResource(R.string.pair_remove), tint = PhantomColors.Gray)
                }
            }
            Spacer(Modifier.height(8.dp))
        }
        PhButton(text = stringResource(R.string.pair_add), kind = PhButtonKind.Text, icon = PhIcons.Add, onClick = { onChange(pairs + ("" to "")) })
    }
}

private fun List<Pair<String, String>>.replaceAt(index: Int, value: Pair<String, String>): List<Pair<String, String>> =
    toMutableList().also { it[index] = value }
