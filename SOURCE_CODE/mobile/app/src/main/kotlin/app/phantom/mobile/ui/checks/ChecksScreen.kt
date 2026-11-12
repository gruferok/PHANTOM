package app.phantom.mobile.ui.checks

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomType

@Composable
fun ChecksScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: ChecksViewModel = viewModel(factory = ChecksViewModel.factory(deps)),
) {
    val list by vm.list.collectAsStateWithLifecycle()

    PhScreen(
        title = stringResource(R.string.checks_title),
        onBack = { nav.popBackStack() },
        floatingActionButton = {
            if (list.isNotEmpty()) {
                ExtendedFloatingActionButton(
                    onClick = { nav.navigate(Routes.checkEdit(0L)) },
                    icon = { Icon(PhIcons.Add, contentDescription = null) },
                    text = { Text(stringResource(R.string.checks_add)) },
                )
            }
        },
    ) {
        if (list.isEmpty()) {
            EmptyState(
                icon = PhIcons.FactCheck,
                title = stringResource(R.string.checks_empty_title),
                message = stringResource(R.string.checks_about),
                actionText = stringResource(R.string.checks_create_ai_studio),
                onAction = { vm.createAiStudioPreset { id -> nav.navigate(Routes.checkEdit(id)) } },
                secondaryText = stringResource(R.string.checks_create_custom),
                onSecondary = { nav.navigate(Routes.checkEdit(0L)) },
            )
        } else {
            LazyColumn(
                modifier = Modifier.weight(1f).fillMaxWidth(),
                contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 96.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                item { InfoBanner(text = stringResource(R.string.checks_about)) }
                items(list, key = { it.id }) { check ->
                    PhCard(onClick = { nav.navigate(Routes.checkEdit(check.id)) }) {
                        Text(text = check.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(
                            text = "${check.method}  ${check.url}",
                            style = PhantomType.code,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
    }
}
