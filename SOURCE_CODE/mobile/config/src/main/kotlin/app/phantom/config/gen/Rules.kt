package app.phantom.config.gen

import app.phantom.config.model.ServerSpec
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.add
import kotlinx.serialization.json.put

internal data class RulesResult(val rules: JsonArray, val ruleSets: JsonArray, val usedServerIds: Set<Long>)

/** Builds `route.rules`/`route.rule_set`. A rule whose rule-set file or `server:<id>` target is missing is skipped, with a warning — never silently redirected. */
internal object Rules {
    fun build(
        route: RouteSpec,
        ruleSetFiles: Map<String, String>,
        ruleServers: Map<Long, ServerSpec>,
        warnings: MutableList<String>,
    ): RulesResult {
        val rules = mutableListOf<JsonObject>()
        val usedRuleSets = LinkedHashSet<String>()
        val usedServerIds = LinkedHashSet<Long>()

        for (rule in route.rules) {
            val label = rule.name.ifEmpty { "?" }

            val missingRuleSets = rule.ruleSet.filterNot { ruleSetFiles.containsKey(it) }
            if (missingRuleSets.isNotEmpty()) {
                warnings += "rule «$label»: rule-set missing: ${missingRuleSets.joinToString(", ")}"
                continue
            }

            var outboundTag = rule.outbound
            if (rule.outbound.startsWith("server:")) {
                val idText = rule.outbound.removePrefix("server:")
                val id = idText.toLongOrNull()
                val server = id?.let { ruleServers[it] }
                if (server == null) {
                    warnings += "rule «$label»: server $idText not found"
                    continue
                }
                if (server.protocol == "wireguard") {
                    warnings += "rule «$label»: server $idText is WireGuard, not supported"
                    continue
                }
                usedServerIds += id
                outboundTag = "rule-$id"
            }

            rule.ruleSet.forEach { usedRuleSets += it }
            rules += buildRuleObject(rule, outboundTag)
        }

        val ruleSetArray = buildJsonArray {
            for (name in usedRuleSets) {
                add(buildJsonObject {
                    put("type", "local")
                    put("tag", name)
                    put("format", "binary")
                    put("path", ruleSetFiles.getValue(name))
                })
            }
        }

        return RulesResult(JsonArray(rules), ruleSetArray, usedServerIds)
    }

    private fun buildRuleObject(rule: RuleSpec, outboundTag: String): JsonObject = buildJsonObject {
        rule.ipVersion?.let { put("ip_version", it) }
        if (rule.network.isNotEmpty()) put("network", strArray(rule.network))
        if (rule.protocol.isNotEmpty()) put("protocol", strArray(rule.protocol))
        if (rule.domain.isNotEmpty()) put("domain", strArray(rule.domain))
        if (rule.domainSuffix.isNotEmpty()) put("domain_suffix", strArray(rule.domainSuffix))
        if (rule.domainKeyword.isNotEmpty()) put("domain_keyword", strArray(rule.domainKeyword))
        if (rule.domainRegex.isNotEmpty()) put("domain_regex", strArray(rule.domainRegex))
        if (rule.sourceIpCidr.isNotEmpty()) put("source_ip_cidr", strArray(rule.sourceIpCidr))
        if (rule.sourceIpIsPrivate) put("source_ip_is_private", true)
        if (rule.ipCidr.isNotEmpty()) put("ip_cidr", strArray(rule.ipCidr))
        if (rule.ipIsPrivate) put("ip_is_private", true)
        if (rule.sourcePort.isNotEmpty()) put("source_port", intArray(rule.sourcePort))
        if (rule.sourcePortRange.isNotEmpty()) put("source_port_range", strArray(rule.sourcePortRange))
        if (rule.port.isNotEmpty()) put("port", intArray(rule.port))
        if (rule.portRange.isNotEmpty()) put("port_range", strArray(rule.portRange))
        if (rule.ruleSet.isNotEmpty()) put("rule_set", strArray(rule.ruleSet))
        if (rule.packageName.isNotEmpty()) put("package_name", strArray(rule.packageName))
        if (rule.wifiSsid.isNotEmpty()) put("wifi_ssid", strArray(rule.wifiSsid))
        if (rule.wifiBssid.isNotEmpty()) put("wifi_bssid", strArray(rule.wifiBssid))
        if (rule.invert) put("invert", true)
        put("action", rule.action)
        when (rule.action) {
            "route" -> put("outbound", outboundTag)
            "reject" -> rule.rejectMethod?.let { put("method", it) }
            "sniff" -> if (rule.sniffers.isNotEmpty()) put("sniffer", strArray(rule.sniffers))
            "resolve" -> rule.strategy?.let { put("strategy", it) }
            else -> {} // hijack-dns and any other action carries no extra fields here
        }
    }

    private fun strArray(items: List<String>) = buildJsonArray { items.forEach { add(it) } }
    private fun intArray(items: List<Int>) = buildJsonArray { items.forEach { add(it) } }
}
