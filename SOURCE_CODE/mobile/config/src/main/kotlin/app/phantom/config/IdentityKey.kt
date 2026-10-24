package app.phantom.config

import app.phantom.config.model.ServerSpec
import java.security.MessageDigest

/**
 * Stable identity for a server, used to merge subscription updates without losing measurements
 * (spec 5.3, 5.2 step 4): address, port, credentials, flow, transport shape and TLS/reality
 * identity, hashed. Deliberately excludes the display name and anything cosmetic (uTLS
 * fingerprint, alpn) so renaming a server or switching its fingerprint doesn't change its key.
 * Byte-for-byte compatibility with the desktop's `Outbound::ExportIdentity()` is not required.
 */
object IdentityKey {
    fun of(spec: ServerSpec): String {
        val fields = sortedMapOf<String, Any>(
            "protocol" to spec.protocol,
            "address" to spec.address,
            "port" to spec.port,
        )
        spec.uuid?.let { fields["uuid"] = it }
        spec.password?.let { fields["password"] = it }
        spec.method?.let { fields["method"] = it }
        spec.flow?.let { fields["flow"] = it }

        spec.transport?.let { t ->
            val transportFields = sortedMapOf<String, Any>("type" to t.type)
            t.path?.let { transportFields["path"] = it }
            t.host?.let { transportFields["host"] = it }
            t.serviceName?.let { transportFields["serviceName"] = it }
            fields["transport"] = transportFields
        }

        spec.tls?.let { tls ->
            val tlsFields = sortedMapOf<String, Any>("security" to tls.security)
            tls.sni?.let { tlsFields["sni"] = it }
            tls.realityPublicKey?.let { tlsFields["realityPublicKey"] = it }
            tls.realityShortId?.let { tlsFields["realityShortId"] = it }
            fields["tls"] = tlsFields
        }

        spec.hysteria?.obfsPassword?.let {
            fields["hysteria"] = sortedMapOf("obfsPassword" to it)
        }

        spec.wireguard?.peerPublicKey?.let {
            fields["wireguard"] = sortedMapOf("peerPublicKey" to it)
        }

        val canonical = toJson(fields)
        val digest = MessageDigest.getInstance("SHA-256").digest(canonical.toByteArray(Charsets.UTF_8))
        return digest.joinToString("") { "%02x".format(it) }
    }

    private fun toJson(value: Any): String = when (value) {
        is Map<*, *> -> value.entries.joinToString(",", prefix = "{", postfix = "}") { (k, v) ->
            "${quote(k.toString())}:${toJson(v!!)}"
        }
        is Int -> value.toString()
        is String -> quote(value)
        else -> quote(value.toString())
    }

    private fun quote(s: String): String {
        val sb = StringBuilder(s.length + 2)
        sb.append('"')
        for (c in s) {
            when (c) {
                '"' -> sb.append("\\\"")
                '\\' -> sb.append("\\\\")
                '\n' -> sb.append("\\n")
                '\r' -> sb.append("\\r")
                '\t' -> sb.append("\\t")
                else -> if (c.code < 0x20) sb.append("\\u%04x".format(c.code)) else sb.append(c)
            }
        }
        sb.append('"')
        return sb.toString()
    }
}
