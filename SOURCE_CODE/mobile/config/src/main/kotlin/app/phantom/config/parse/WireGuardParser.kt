package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.WireGuard

/** `wireguard://host:port?private_key=...&public_key=...&address=ip%2Fmask,...&mtu=...&reserved=1,2,3#name`. */
internal object WireGuardParser {
    fun parse(link: String): ServerSpec? {
        val parsed = parseUrl(link) ?: return null
        if (parsed.scheme != "wireguard") return null
        if (parsed.host.isEmpty()) return null

        val privateKey = parsed.query["private_key"]?.ifEmpty { null } ?: return null
        val peerPublicKey = parsed.query["public_key"]?.ifEmpty { null }
            ?: parsed.query["peer_public_key"]?.ifEmpty { null } ?: return null

        val localAddress = parsed.query["address"]
            ?.split(",")
            ?.map { it.trim() }
            ?.filter { it.isNotEmpty() }
            ?: emptyList()
        val reserved = parsed.query["reserved"]
            ?.split(",")
            ?.mapNotNull { it.trim().toIntOrNull() }
            ?: emptyList()

        return ServerSpec(
            protocol = "wireguard",
            name = parsed.fragment ?: "",
            address = parsed.host,
            port = parsed.port ?: 51820,
            core = CoreKind.SINGBOX,
            wireguard = WireGuard(
                privateKey = privateKey,
                peerPublicKey = peerPublicKey,
                preSharedKey = parsed.query["pre_shared_key"]?.ifEmpty { null },
                localAddress = localAddress,
                reserved = reserved,
                mtu = parsed.query["mtu"]?.toIntOrNull(),
            ),
        )
    }
}
