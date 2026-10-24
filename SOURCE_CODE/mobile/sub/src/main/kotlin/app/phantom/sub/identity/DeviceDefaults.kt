package app.phantom.sub.identity

/** The device details an identity falls back to when a field says INHERIT (spec 5.1). */
data class DeviceDefaults(
    val userAgent: String,
    val hwid: String,
    val os: String,
    val osVersion: String,
    val model: String,
)

/**
 * Formats [DeviceDefaults] from raw values. Android-specific lookups (`Build.*`,
 * `SettingsStore.installHwid()`) stay out of `:sub` so it remains plain-JVM testable; per task
 * 8's controller ruling, the `:service` lane gathers those values and calls this factory:
 * `versionName` is the app's version name, `hwid` comes from `SettingsStore.installHwid()`,
 * `osRelease` is `Build.VERSION.RELEASE`, `manufacturer`/`model` are `Build.MANUFACTURER`/
 * `Build.MODEL`.
 */
fun buildDeviceDefaults(
    versionName: String,
    hwid: String,
    osRelease: String,
    manufacturer: String,
    model: String,
): DeviceDefaults = DeviceDefaults(
    userAgent = "PHANTOM-Mobile/$versionName",
    hwid = hwid,
    os = "Android",
    osVersion = "Android $osRelease",
    model = "$manufacturer $model",
)
