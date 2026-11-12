package app.phantom.config.model

import kotlinx.serialization.Serializable

/** Which core builds and runs this server's outbound (spec 7.1: everything sing-box can do goes to sing-box). */
enum class CoreKind { SINGBOX, XRAY }

@Serializable
data class Transport(
    val type: String,
    val path: String? = null,
    val host: String? = null,
    val serviceName: String? = null,
    val mode: String? = null,
    val extra: String? = null,
)

@Serializable
data class Tls(
    val security: String,
    val sni: String? = null,
    val alpn: List<String> = emptyList(),
    val fingerprint: String? = null,
    val insecure: Boolean = false,
    val realityPublicKey: String? = null,
    val realityShortId: String? = null,
    val spiderX: String? = null,
)

@Serializable
data class Hysteria(
    val obfsType: String? = null,
    val obfsPassword: String? = null,
    val upMbps: Int? = null,
    val downMbps: Int? = null,
    val serverPorts: String? = null,
)

@Serializable
data class Tuic(
    val congestion: String? = null,
    val udpRelayMode: String? = null,
)

@Serializable
data class WireGuard(
    val privateKey: String,
    val peerPublicKey: String,
    val preSharedKey: String? = null,
    val localAddress: List<String>,
    val reserved: List<Int> = emptyList(),
    val mtu: Int? = null,
)

/** Normalised form of one share link, produced by [app.phantom.config.parse.LinkParser]. */
@Serializable
data class ServerSpec(
    val protocol: String, // vless | vmess | trojan | shadowsocks | hysteria2 | tuic | wireguard
    val name: String,
    val address: String,
    val port: Int,
    val core: CoreKind,
    val uuid: String? = null,
    val password: String? = null,
    val method: String? = null,
    val flow: String? = null,
    val alterId: Int? = null,
    val security: String? = null,
    val transport: Transport? = null,
    val tls: Tls? = null,
    val hysteria: Hysteria? = null,
    val tuic: Tuic? = null,
    val wireguard: WireGuard? = null,
)
