package app.phantom.mobile.ui.identity

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem

@Composable
fun IdentitiesScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: IdentityViewModel = viewModel(factory = IdentityViewModel.factory(deps)),
) {
    val list by vm.list.collectAsStateWithLifecycle()

    PhScreen(
        title = stringResource(R.string.identities_title),
        onBack = { nav.popBackStack() },
        floatingActionButton = {
            if (list.isNotEmpty()) {
                ExtendedFloatingActionButton(
                    onClick = { nav.navigate(Routes.identityEdit(0L)) },
                    icon = { Icon(PhIcons.Add, contentDescription = null) },
                    text = { Text(stringResource(R.string.identities_add)) },
                )
            }
        },
    ) {
        if (list.isEmpty()) {
            EmptyState(
                icon = PhIcons.Fingerprint,
                title = stringResource(R.string.identities_empty_title),
                message = stringResource(R.string.identities_about),
                actionText = stringResource(R.string.identities_add),
                onAction = { nav.navigate(Routes.identityEdit(0L)) },
            )
        } else {
            Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
                InfoBanner(text = stringResource(R.string.identities_about))
                Spacer(Modifier.height(12.dp))
                PhListGroup {
                    list.forEach { identity ->
                        PhListItem(
                            title = identity.name,
                            icon = PhIcons.Fingerprint,
                            onClick = { nav.navigate(Routes.identityEdit(identity.id)) },
                            trailing = { ChevronIcon() },
                        )
                    }
                }
                Spacer(Modifier.height(96.dp))
            }
        }
    }
}
