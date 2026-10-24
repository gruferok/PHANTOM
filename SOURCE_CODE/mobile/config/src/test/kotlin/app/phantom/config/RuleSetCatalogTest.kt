package app.phantom.config

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

// Exercises the minimal test srslist.json (geoip-ru, geoip-ru-blocked, geoip-ru-blocked-community)
// the real one (mobile/tools/srslist-to-json.ps1's output, ~2200 entries) lands on merge.
class RuleSetCatalogTest {
    @Test fun urlOfKnownName() {
        assertEquals(
            "https://raw.githubusercontent.com/MetaCubeX/meta-rules-dat/sing/geo/geoip/ru.srs",
            RuleSetCatalog.urlOf("geoip-ru"),
        )
    }

    @Test fun urlOfUnknownNameIsNull() {
        assertNull(RuleSetCatalog.urlOf("no-such-rule-set"))
    }

    @Test fun namesListsTheCatalogue() {
        assertTrue(RuleSetCatalog.names.containsAll(listOf("geoip-ru", "geoip-ru-blocked", "geoip-ru-blocked-community")))
    }
}
