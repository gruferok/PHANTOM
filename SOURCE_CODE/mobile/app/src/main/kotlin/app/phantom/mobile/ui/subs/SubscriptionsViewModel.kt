package app.phantom.mobile.ui.subs

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.AppDependencies
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** Subscriptions list + editor (spec 10 p.3, spec 5.1/5.2). */
class SubscriptionsViewModel(
    private val subscriptions: SubscriptionRepo,
    private val identities: IdentityRepo,
    private val updater: suspend () -> app.phantom.sub.SubscriptionUpdater,
) : ViewModel() {

    val list = subscriptions.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<SubscriptionEntity>())
    val identitiesList = identities.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<IdentityEntity>())

    suspend fun get(id: Long): SubscriptionEntity? = subscriptions.getById(id)

    fun add(name: String, url: String, identityId: Long?, autoUpdateHours: Int) {
        viewModelScope.launch {
            val id = subscriptions.insert(SubscriptionEntity(name = name, url = url, identityId = identityId, autoUpdateHours = autoUpdateHours))
            refresh(id)
        }
    }

    fun save(entity: SubscriptionEntity) {
        viewModelScope.launch { subscriptions.update(entity) }
    }

    fun delete(id: Long) {
        viewModelScope.launch { subscriptions.delete(id) }
    }

    /** GET + parse + merge (spec 5.2); writes `lastUpdateError`/`unparsedCount` on the entity itself. */
    fun refresh(id: Long) {
        viewModelScope.launch { updater().update(id) }
    }

    companion object {
        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer { SubscriptionsViewModel(deps.subscriptions, deps.identities) { deps.subscriptionUpdater() } }
        }
    }
}
