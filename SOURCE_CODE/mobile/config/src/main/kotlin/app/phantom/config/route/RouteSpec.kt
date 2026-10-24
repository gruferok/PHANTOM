package app.phantom.config.route

import kotlinx.serialization.Serializable

enum class AppsMode { ALL, ONLY, EXCEPT }

@Serializable
data class RuleSpec(
    val name: String = "", val ipVersion: Int? = null, val network: List<String> = emptyList(), val protocol: List<String> = emptyList(),
    val domain: List<String> = emptyList(), val domainSuffix: List<String> = emptyList(), val domainKeyword: List<String> = emptyList(), val domainRegex: List<String> = emptyList(),
    val sourceIpCidr: List<String> = emptyList(), val sourceIpIsPrivate: Boolean = false, val ipCidr: List<String> = emptyList(), val ipIsPrivate: Boolean = false,
    val sourcePort: List<Int> = emptyList(), val sourcePortRange: List<String> = emptyList(), val port: List<Int> = emptyList(), val portRange: List<String> = emptyList(),
    val ruleSet: List<String> = emptyList(), val packageName: List<String> = emptyList(), val wifiSsid: List<String> = emptyList(), val wifiBssid: List<String> = emptyList(),
    val invert: Boolean = false, val action: String = "route", val outbound: String = "proxy",   // proxy | direct | block | server:<id>
    val rejectMethod: String? = null, val sniffers: List<String> = emptyList(), val strategy: String? = null,
)

@Serializable
data class RouteSpec(val rules: List<RuleSpec>, val final: String = "proxy", val appsMode: AppsMode = AppsMode.ALL, val apps: List<String> = emptyList())
