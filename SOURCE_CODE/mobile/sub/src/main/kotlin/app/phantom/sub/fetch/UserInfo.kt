package app.phantom.sub.fetch

/** Parsed `subscription-userinfo` response header: `upload=..; download=..; total=..; expire=..`. */
data class UserInfo(val upload: Long, val download: Long, val total: Long, val expire: Long)
