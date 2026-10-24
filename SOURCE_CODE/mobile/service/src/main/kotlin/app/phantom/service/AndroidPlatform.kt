package app.phantom.service

import android.Manifest
import android.content.pm.PackageManager
import android.net.ConnectivityManager
import android.net.IpPrefix
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.VpnService
import android.net.wifi.WifiManager
import android.os.Build
import android.os.ParcelFileDescriptor
import android.util.Log
import app.phantom.core.phantomcore.ConnectionOwner
import app.phantom.core.phantomcore.InterfaceUpdateListener
import app.phantom.core.phantomcore.NetworkInterfaceIterator
import app.phantom.core.phantomcore.Phantomcore
import app.phantom.core.phantomcore.Platform
import app.phantom.core.phantomcore.RoutePrefix
import app.phantom.core.phantomcore.RoutePrefixIterator
import app.phantom.core.phantomcore.StringIterator
import app.phantom.core.phantomcore.TunOptions
import app.phantom.core.phantomcore.WIFIState
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import app.phantom.core.phantomcore.Notification as CoreNotification
import app.phantom.core.phantomcore.NetworkInterface as CoreInterface

/**
 * The core's view of Android (the libbox platform interface): the tun comes from
 * [VpnService.Builder] with the options the core computed from the config, sockets
 * are protected, connection owners resolve to packages for `package_name` rules.
 */
class AndroidPlatform(private val service: VpnService, private val session: String) : Platform {

    private val connectivity = service.getSystemService(ConnectivityManager::class.java)
    private var networkCallback: ConnectivityManager.NetworkCallback? = null

    @Volatile
    private var tun: ParcelFileDescriptor? = null

    override fun usePlatformAutoDetectInterfaceControl(): Boolean = true

    override fun autoDetectInterfaceControl(fd: Int) {
        if (!service.protect(fd)) throw IOException("protect($fd) failed")
    }

    override fun openTun(options: TunOptions): Int {
        val builder = service.Builder()
            .setSession(session)
            .setMtu(options.mtu)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) builder.setMetered(false)

        val inet4 = options.inet4Address.toList()
        val inet6 = options.inet6Address.toList()
        inet4.forEach { builder.addAddress(it.address(), it.prefix()) }
        inet6.forEach { builder.addAddress(it.address(), it.prefix()) }

        if (options.autoRoute) {
            options.dnsServerAddress.toList().forEach { builder.addDnsServer(it) }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                val routes4 = options.inet4RouteAddress.toList()
                val routes6 = options.inet6RouteAddress.toList()
                if (routes4.isNotEmpty()) routes4.forEach { builder.addRoute(it.ipPrefix()) }
                else if (inet4.isNotEmpty()) builder.addRoute("0.0.0.0", 0)
                if (routes6.isNotEmpty()) routes6.forEach { builder.addRoute(it.ipPrefix()) }
                else if (inet6.isNotEmpty()) builder.addRoute("::", 0)
                options.inet4RouteExcludeAddress.toList().forEach { builder.excludeRoute(it.ipPrefix()) }
                options.inet6RouteExcludeAddress.toList().forEach { builder.excludeRoute(it.ipPrefix()) }
            } else {
                // Before 13 there is no excludeRoute: the core hands the ranges with the exclusions cut out.
                options.inet4RouteRange.toList().forEach { builder.addRoute(it.address(), it.prefix()) }
                options.inet6RouteRange.toList().forEach { builder.addRoute(it.address(), it.prefix()) }
            }
        }

        // Android takes either an allow list or a deny list, never both.
        val include = options.includePackage.toList().filter { it != service.packageName }
        if (include.isNotEmpty()) {
            include.forEach { name ->
                try {
                    builder.addAllowedApplication(name)
                } catch (_: PackageManager.NameNotFoundException) {
                    Log.w(TAG, "include_package: $name is not installed")
                }
            }
        } else {
            (options.excludePackage.toList() + service.packageName).distinct().forEach { name ->
                try {
                    builder.addDisallowedApplication(name)
                } catch (_: PackageManager.NameNotFoundException) {
                    Log.w(TAG, "exclude_package: $name is not installed")
                }
            }
        }

        val tun = builder.establish() ?: throw IOException("VPN не разрешён: VpnService.Builder.establish() вернул null")
        // The core works on a dup of the fd; this one is ours to close, or the VPN outlives the core.
        val previous = this.tun
        this.tun = tun
        previous?.let { closeLogged(it) }
        // fd numbers go to logcat: the app once died on a double close of fd 93 while the core
        // stopped (fdsan), and such a report can only be matched against them.
        Log.i(TAG, "tun opened: fd ${tun.fd}")
        return tun.fd
    }

    /** Closes the tun after the core has stopped: until then Android keeps the VPN up. */
    fun closeTun() {
        tun?.let { closeLogged(it) }
        tun = null
    }

    private fun closeLogged(tun: ParcelFileDescriptor) {
        Log.i(TAG, "tun closing: fd ${runCatching { tun.fd }.getOrDefault(-1)}")
        runCatching { tun.close() }
    }

    override fun findConnectionOwner(
        ipProtocol: Int,
        sourceAddress: String,
        sourcePort: Int,
        destinationAddress: String,
        destinationPort: Int,
    ): ConnectionOwner {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            if (!ownerWarned) {
                ownerWarned = true
                Log.w(TAG, "Android ${Build.VERSION.RELEASE}: connection owners need Android 10, package_name rules do not match")
            }
            throw IOException("connection owner needs Android 10")
        }
        val uid = connectivity.getConnectionOwnerUid(
            ipProtocol,
            InetSocketAddress(sourceAddress, sourcePort),
            InetSocketAddress(destinationAddress, destinationPort),
        )
        if (uid == android.os.Process.INVALID_UID) throw IOException("connection owner not found")
        return ConnectionOwner().apply { userId = uid }
    }

    override fun packageNameByUid(uid: Int): String =
        service.packageManager.getPackagesForUid(uid)?.firstOrNull() ?: throw IOException("no package for uid $uid")

    override fun uidByPackageName(packageName: String): Int = service.packageManager.getPackageUid(packageName, 0)

    override fun startDefaultInterfaceMonitor(listener: InterfaceUpdateListener) {
        val callback = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) = report(network)
            override fun onCapabilitiesChanged(network: Network, capabilities: NetworkCapabilities) = report(network)
            override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) = report(network)
            override fun onLost(network: Network) = listener.updateDefaultInterface("", -1, false, false)

            private fun report(network: Network) {
                val caps = connectivity.getNetworkCapabilities(network)
                // Never our own tun, even when it is the only network left.
                if (caps?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true) return
                val name = connectivity.getLinkProperties(network)?.interfaceName ?: return
                val index = java.net.NetworkInterface.getByName(name)?.index ?: return
                val metered = caps?.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED) == false
                listener.updateDefaultInterface(name, index, metered, false)
            }
        }
        // The app is excluded from its own VPN, so its default network is the real one.
        connectivity.registerDefaultNetworkCallback(callback)
        networkCallback = callback
    }

    override fun closeDefaultInterfaceMonitor(listener: InterfaceUpdateListener) {
        networkCallback?.let { runCatching { connectivity.unregisterNetworkCallback(it) } }
        networkCallback = null
    }

    override fun getInterfaces(): NetworkInterfaceIterator {
        val result = mutableListOf<CoreInterface>()
        @Suppress("DEPRECATION")
        for (network in connectivity.allNetworks) {
            val link = connectivity.getLinkProperties(network) ?: continue
            val name = link.interfaceName ?: continue
            val java = java.net.NetworkInterface.getByName(name) ?: continue
            val caps = connectivity.getNetworkCapabilities(network)
            // Our own tun is not a way out.
            if (caps?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true) continue
            result += CoreInterface().apply {
                index = java.index
                mtu = java.mtu
                this.name = name
                // Go parses these with netip.MustParsePrefix: no "%scope" suffix.
                addresses = Strings(link.linkAddresses.map { "${it.address.plainHost()}/${it.prefixLength}" })
                flags = linkFlags(java)
                type = when {
                    caps == null -> Phantomcore.InterfaceTypeOther
                    caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> Phantomcore.InterfaceTypeWIFI
                    caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) -> Phantomcore.InterfaceTypeCellular
                    caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> Phantomcore.InterfaceTypeEthernet
                    else -> Phantomcore.InterfaceTypeOther
                }
                dnsServer = Strings(link.dnsServers.map { it.plainHost() })
                // The default route's gateway, as the official client gives it: with none the core
                // would look it up through netlink, which Android denies to apps.
                gateway = Strings(
                    link.routes.filter { it.isDefaultRoute }
                        .mapNotNull { it.gateway?.takeUnless { gw -> gw.isAnyLocalAddress }?.plainHost() },
                )
                metered = caps?.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED) == false
            }
        }
        return Interfaces(result)
    }

    override fun underNetworkExtension(): Boolean = false

    override fun includeAllNetworks(): Boolean = false

    /** For `wifi_ssid`/`wifi_bssid` rules; without the location permission Android hides the SSID. */
    override fun readWIFIState(): WIFIState? {
        if (service.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) return null
        val wifi = service.applicationContext.getSystemService(WifiManager::class.java) ?: return null
        @Suppress("DEPRECATION")
        val info = wifi.connectionInfo ?: return null
        @Suppress("DEPRECATION")
        val ssid = info.ssid?.removeSurrounding("\"") ?: return null
        if (ssid.isEmpty() || ssid == WifiManager.UNKNOWN_SSID) return null
        @Suppress("DEPRECATION")
        return WIFIState(ssid, info.bssid.orEmpty())
    }

    override fun clearDNSCache() {}

    override fun sendNotification(notification: CoreNotification) {
        Log.i(TAG, "core notification: ${notification.title}")
    }

    // Values of IFF_* from linux/if.h, as net.linkFlags on the Go side reads them.
    private fun linkFlags(i: java.net.NetworkInterface): Int {
        var flags = 0
        if (i.isUp) flags = flags or 0x1 or 0x40 // IFF_UP | IFF_RUNNING
        if (i.isLoopback) flags = flags or 0x8
        if (i.isPointToPoint) flags = flags or 0x10
        if (i.supportsMulticast()) flags = flags or 0x1000
        return flags
    }

    private fun InetAddress.plainHost(): String = hostAddress!!.substringBefore('%')

    private fun RoutePrefix.ipPrefix(): IpPrefix = IpPrefix(InetAddress.getByName(address()), prefix())

    private fun RoutePrefixIterator.toList(): List<RoutePrefix> {
        val out = mutableListOf<RoutePrefix>()
        while (hasNext()) out += next()
        return out
    }

    private fun StringIterator.toList(): List<String> {
        val out = mutableListOf<String>()
        while (hasNext()) out += next()
        return out
    }

    private class Strings(values: List<String>) : StringIterator {
        private val it = values.iterator()
        private val size = values.size
        override fun len(): Int = size
        override fun hasNext(): Boolean = it.hasNext()
        override fun next(): String = it.next()
    }

    private class Interfaces(values: List<CoreInterface>) : NetworkInterfaceIterator {
        private val it = values.iterator()
        override fun hasNext(): Boolean = it.hasNext()
        override fun next(): CoreInterface = it.next()
    }

    private companion object {
        const val TAG = "PhantomPlatform"

        @Volatile
        var ownerWarned = false
    }
}
