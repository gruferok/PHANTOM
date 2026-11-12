package app.phantom.config.gen

import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.add
import kotlinx.serialization.json.put

/** Builds the sing-box `dns` section (spec 7.2): a remote resolver through the proxy, a local one for server domains. */
internal object Dns {
    const val DIRECT_TAG = "dns-direct"

    fun build(settings: CoreSettings, serverDomains: List<String>): JsonObject = buildJsonObject {
        put("servers", buildJsonArray {
            add(buildJsonObject {
                for ((k, v) in dnsServerObject(settings.remoteDns)) put(k, v)
                put("tag", "dns-remote")
                put("detour", "proxy")
            })
            add(buildJsonObject {
                put("type", "local")
                put("tag", DIRECT_TAG)
            })
        })
        put("rules", buildJsonArray {
            if (serverDomains.isNotEmpty()) {
                add(buildJsonObject {
                    put("domain", buildJsonArray { serverDomains.forEach { add(it) } })
                    put("server", DIRECT_TAG)
                })
            }
        })
        put("final", "dns-remote")
    }

    /** Parses `scheme://host[:port][/path]` (or `local`) into sing-box's structured DNS server object. */
    private fun dnsServerObject(address: String): JsonObject {
        if (address == "local" || address.startsWith("local")) return buildJsonObject { put("type", "local") }

        var rest = address
        var type = "udp"
        for (scheme in listOf("tcp", "tls", "quic", "https", "h3")) {
            if (rest.startsWith("$scheme://")) {
                type = scheme
                rest = rest.removePrefix("$scheme://")
                break
            }
        }

        var path = ""
        if (type == "https" || type == "h3") {
            val slash = rest.indexOf('/')
            if (slash >= 0) {
                path = rest.substring(slash)
                rest = rest.substring(0, slash)
            }
        }

        var host = rest
        var port: Int? = null
        val colon = rest.lastIndexOf(':')
        if (colon >= 0) {
            val p = rest.substring(colon + 1).toIntOrNull()
            if (p != null) {
                port = p
                host = rest.substring(0, colon)
            }
        }

        return buildJsonObject {
            put("type", type)
            put("server", host)
            port?.let { put("server_port", it) }
            if (path.isNotEmpty()) put("path", path)
        }
    }
}
