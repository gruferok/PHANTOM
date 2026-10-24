package app.phantom.mobile.ui.identity

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.repo.IdentityRepo
import app.phantom.mobile.AppDependencies
import app.phantom.sub.identity.DeviceDefaults
import app.phantom.sub.identity.IdentityResolver
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** Identities list + editor (spec 10 p.4, spec 5.1/5.3). */
class IdentityViewModel(
    private val identities: IdentityRepo,
    private val deviceDefaultsProvider: suspend () -> DeviceDefaults,
) : ViewModel() {

    val list = identities.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<IdentityEntity>())

    private val _device = MutableStateFlow<DeviceDefaults?>(null)
    val device: StateFlow<DeviceDefaults?> = _device.asStateFlow()

    init {
        viewModelScope.launch { _device.value = deviceDefaultsProvider() }
    }

    suspend fun get(id: Long): IdentityEntity? = identities.getById(id)

    fun save(entity: IdentityEntity) {
        viewModelScope.launch { if (entity.id == 0L) identities.insert(entity) else identities.update(entity) }
    }

    fun delete(id: Long) {
        viewModelScope.launch { identities.delete(id) }
    }

    /** "What goes into the request" preview against the phone's own defaults (spec 10 p.4). */
    fun preview(identity: IdentityEntity): List<String> = _device.value?.let { preview(identity, it) } ?: emptyList()

    companion object {
        /** Pure: exactly [IdentityResolver.resolve]'s result, formatted as "Name: value" lines
         * (`?name: value` for URL params, which don't become headers). JVM-testable without a
         * ViewModel instance. */
        fun preview(identity: IdentityEntity, device: DeviceDefaults): List<String> {
            val resolved = IdentityResolver.resolve(identity, device)
            val lines = mutableListOf<String>()
            resolved.userAgent?.let { lines += "User-Agent: $it" }
            resolved.headers.forEach { (name, value) -> lines += "$name: $value" }
            resolved.urlParams.forEach { (name, value) -> lines += "?$name: $value" }
            return lines
        }

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer { IdentityViewModel(deps.identities) { deps.runtime.deviceDefaults() } }
        }
    }
}
