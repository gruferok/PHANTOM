package app.phantom.config

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive

/**
 * name -> rule-set download URL, loaded from the classpath resource `srslist.json`
 * (`mobile/tools/srslist-to-json.ps1` generates it from throneproj/routeprofiles' `srslist.h`).
 * Tolerates a missing or unreadable resource (empty catalogue) rather than throwing, since the
 * real generated file is produced by a separate build step and isn't always present (e.g. in a
 * branch that hasn't merged it yet).
 */
object RuleSetCatalog {
    private val table: Map<String, String> by lazy { load() }

    fun urlOf(name: String): String? = table[name]

    val names: Set<String> get() = table.keys

    private fun load(): Map<String, String> {
        val text = runCatching {
            javaClass.classLoader?.getResourceAsStream("srslist.json")?.use { it.readBytes().toString(Charsets.UTF_8) }
        }.getOrNull() ?: return emptyMap()
        return runCatching {
            Json.parseToJsonElement(text).jsonObject.mapValues { (_, v) -> v.jsonPrimitive.content }
        }.getOrDefault(emptyMap())
    }
}
