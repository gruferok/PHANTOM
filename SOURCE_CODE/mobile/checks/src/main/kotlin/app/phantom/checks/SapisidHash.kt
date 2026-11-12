package app.phantom.checks

import java.security.MessageDigest

/**
 * Google session signature (spec 8): `SAPISIDHASH <ts>_<h> SAPISID1PHASH <ts>_<h> SAPISID3PHASH <ts>_<h>`, h = sha1hex("<ts> <SAPISID> <origin>").
 * The timestamp is part of what is signed, so a header is computed for every call.
 */
object SapisidHash {
    fun header(sapisid: String, origin: String, nowSeconds: Long): String {
        val digest = MessageDigest.getInstance("SHA-1")
            .digest("$nowSeconds $sapisid $origin".toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }
        val stamped = "${nowSeconds}_$digest"
        // All three flavours in one value, as the desktop and a browser send them (same digest).
        return "SAPISIDHASH $stamped SAPISID1PHASH $stamped SAPISID3PHASH $stamped"
    }
}
