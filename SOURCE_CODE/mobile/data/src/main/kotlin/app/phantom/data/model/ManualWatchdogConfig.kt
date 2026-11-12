package app.phantom.data.model

import kotlinx.serialization.Serializable

/** Manual-mode watchdog settings (spec 5.1): periodically re-runs [checkId] and reconnects the
 * active server if it fails, while auto mode already does this on its own. */
@Serializable
data class ManualWatchdogConfig(
    val enabled: Boolean = false,
    val intervalMin: Int = 10,
    val checkId: Long? = null,
)
