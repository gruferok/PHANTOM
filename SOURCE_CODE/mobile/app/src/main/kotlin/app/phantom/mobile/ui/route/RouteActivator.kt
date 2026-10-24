package app.phantom.mobile.ui.route

import app.phantom.mobile.SettingsAccess
import app.phantom.service.CoreController
import app.phantom.service.VpnState

/**
 * Makes a routing profile active (spec 10 p.1/p.5: the home screen's quick switcher and the
 * route profile screen's "активировать" share this). A profile change touches inbound/DNS/route,
 * so a running VPN needs a full restart — never just a hot swap (spec 10, service section).
 */
object RouteActivator {
    suspend fun activate(settings: SettingsAccess, controller: CoreController, id: Long) {
        settings.setActiveRoute(id)
        if (controller.state.value is VpnState.Running) controller.restart("routing changed")
    }
}
