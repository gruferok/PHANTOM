package app.phantom.data

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.AppsMode
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import app.phantom.coreapi.auto.AutoModeConfig
import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityField
import org.junit.Assert.assertEquals
import org.junit.Test

class ConvertersTest {
    private val converters = Converters()

    @Test
    fun roundTripsServerSpec() {
        val spec = ServerSpec(
            protocol = "vless",
            name = "n",
            address = "1.2.3.4",
            port = 443,
            core = CoreKind.SINGBOX,
            uuid = "u",
        )

        val json = converters.serverSpecToJson(spec)

        assertEquals(spec, converters.serverSpecFromJson(json))
    }

    @Test
    fun roundTripsRouteSpec() {
        val route = RouteSpec(rules = listOf(RuleSpec(name = "r", domain = listOf("example.com"))), final = "direct", appsMode = AppsMode.ONLY)

        val json = converters.routeSpecToJson(route)

        assertEquals(route, converters.routeSpecFromJson(json))
    }

    @Test
    fun roundTripsIdentityField() {
        val field = IdentityField(mode = FieldMode.CUSTOM, value = "v")

        val json = converters.identityFieldToJson(field)

        assertEquals(field, converters.identityFieldFromJson(json))
    }

    @Test
    fun roundTripsAutoModeConfig() {
        val mode = AutoModeConfig(name = "m", sourceSubscriptionIds = listOf(1, 2), requiredCheckIds = listOf(3))

        val json = converters.autoModeConfigToJson(mode)

        assertEquals(mode, converters.autoModeConfigFromJson(json))
    }

    @Test
    fun roundTripsListOfStringList() {
        val value = listOf(listOf("a", "b"), listOf("c"))

        val json = converters.stringListListToJson(value)

        assertEquals(value, converters.stringListListFromJson(json))
    }
}
