package app.phantom.sub.sync

import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * LAN sync on the phone: who else is on this network, and moving one bundle to or from them.
 *
 * The desktop's counterpart is `pc/src/sync/LanSyncService.cpp`; both end up in the same three
 * pieces — a UDP beacon on [LanSync.DEFAULT_UDP_PORT], a TCP server on an ephemeral port that the
 * beacon advertises, and the same two requests (`GET /v1/bundle` pulls, `POST /v1/bundle` pushes).
 * The framing and the code check are [LanSyncProtocol]'s, so they are the same code here as in the
 * tests, and the payload is the bundle `BundleCodec` already reads and writes.
 *
 * Threading: sockets are blocking, so each loop lives on [Dispatchers.IO] inside [scope] and is
 * cancelled when the service stops. Nothing here touches the database: [bundleProvider] and
 * [bundleReceiver] do, and they are called from those IO coroutines because building or applying a
 * bundle is suspend work.
 *
 * Authorization, in the order a server applies it: a code is never announced, never logged and
 * never in a beacon; a request is served only if the pairing window is open, or if its
 * `x-phantom-code` matches exactly. A device with no code configured refuses everything.
 */
class LanSyncService(
    private val scope: CoroutineScope,
    private val deviceId: String,
    deviceName: String,
    /** Builds this phone's bundle as JSON, or null when there is nothing to send. */
    private val bundleProvider: suspend () -> String?,
    /** Applies a bundle received from a peer; the returned line is shown to the user. */
    private val bundleReceiver: suspend (String) -> String,
) {
    /** What this device is called in other devices' lists. */
    var deviceName: String = deviceName
        set(value) {
            field = value.trim().ifEmpty { "PHANTOM" }
        }

    /** The code a peer must present. Six digits, never sent anywhere by this device. */
    private val _pairingCode = MutableStateFlow(LanSyncProtocol.generateCode())
    val pairingCode: StateFlow<String> = _pairingCode.asStateFlow()

    /** Seconds left in the "allow anyone for two minutes" window; 0 when it is closed. */
    private val _pairingWindowSecondsLeft = MutableStateFlow(0)
    val pairingWindowSecondsLeft: StateFlow<Int> = _pairingWindowSecondsLeft.asStateFlow()

    private val _peers = MutableStateFlow<List<LanSyncPeer>>(emptyList())
    val peers: StateFlow<List<LanSyncPeer>> = _peers.asStateFlow()

    private val _log = MutableSharedFlow<String>(extraBufferCapacity = 64)
    val log: SharedFlow<String> = _log.asSharedFlow()

    /** Set by the user before a pull or a push: the peer's code. */
    var remoteCode: String = ""

    private val running = MutableStateFlow(false)
    val isRunning: StateFlow<Boolean> = running.asStateFlow()

    /** The port the beacon advertises, 0 until [start]. */
    var tcpPort: Int = 0
        private set

    private var serverSocket: ServerSocket? = null
    private var datagramSocket: DatagramSocket? = null
    private var jobs = mutableListOf<Job>()

    /** Peers by id, with the moment each was last heard from; manual peers never expire. */
    private val known = mutableMapOf<String, Pair<LanSyncPeer, Long>>()

    /** Addresses the user typed in, kept apart so the expiry sweep cannot forget them. */
    private val manual = mutableMapOf<String, LanSyncPeer>()

    fun start() {
        if (running.value) return
        val server = try {
            ServerSocket(0)
        } catch (e: IOException) {
            say("Не удалось открыть порт: ${e.message}")
            return
        }
        serverSocket = server
        tcpPort = server.localPort

        val socket = try {
            // Bound to the beacon port; SO_REUSEADDR is what lets a phone and a PC share a
            // network without fighting over it.
            DatagramSocket(null).apply {
                reuseAddress = true
                broadcast = true
                soTimeout = 1000
                bind(InetSocketAddress(LanSync.DEFAULT_UDP_PORT))
            }
        } catch (e: IOException) {
            say("Не удалось слушать объявления: ${e.message}")
            server.close()
            serverSocket = null
            tcpPort = 0
            return
        }
        datagramSocket = socket
        running.value = true

        jobs += scope.launch(Dispatchers.IO) { beaconLoop() }
        jobs += scope.launch(Dispatchers.IO) { listenLoop(socket) }
        jobs += scope.launch(Dispatchers.IO) { acceptLoop(server) }
        jobs += scope.launch(Dispatchers.IO) { expireLoop() }
        jobs += scope.launch(Dispatchers.IO) { windowLoop() }
        say("Готово к синхронизации")
    }

    fun stop() {
        running.value = false
        jobs.forEach { it.cancel() }
        jobs.clear()
        // Close after cancelling, so a loop blocked in accept()/receive() is woken by the cancel
        // rather than by an exception it would report as a failure.
        runCatching { datagramSocket?.close() }
        runCatching { serverSocket?.close() }
        datagramSocket = null
        serverSocket = null
        tcpPort = 0
        synchronized(known) { known.clear() }
        _peers.value = manual.values.toList()
        _pairingWindowSecondsLeft.value = 0
    }

    fun regenerateCode() {
        _pairingCode.value = LanSyncProtocol.generateCode()
    }

    /** Lets any peer on the network through for [seconds], which is the user's explicit consent. */
    fun openPairingWindow(seconds: Int = 120) {
        _pairingWindowSecondsLeft.value = seconds.coerceIn(1, 600)
    }

    /** Adds a peer by address, for networks where broadcasts do not reach (some APs drop them). */
    fun addPeerByAddress(host: String, port: Int, name: String = "") {
        val cleanHost = host.trim()
        if (cleanHost.isEmpty() || port <= 0 || port > 65535) {
            say("Адрес должен быть вида 192.168.1.5:45678")
            return
        }
        val peer = LanSyncPeer(
            id = "manual:$cleanHost:$port",
            name = name.ifBlank { cleanHost },
            platform = "manual",
            host = cleanHost,
            port = port,
        )
        synchronized(known) {
            manual[peer.id] = peer
            known[peer.id] = peer to System.currentTimeMillis()
        }
        publishPeers()
    }

    // --- discovery ---

    private suspend fun beaconLoop() {
        val socket = datagramSocket ?: return
        val targets = broadcastAddresses()
        while (running.value) {
            val text = LanSyncBeacons.encode(
                LanSyncBeacon(id = deviceId, name = deviceName, platform = LanSync.PLATFORM, port = tcpPort),
            )
            val bytes = text.toByteArray(Charsets.UTF_8)
            for (target in targets) {
                runCatching {
                    socket.send(DatagramPacket(bytes, bytes.size, target, LanSync.DEFAULT_UDP_PORT))
                }
            }
            delay(2000)
        }
    }

    /**
     * The limited broadcast address, plus every interface's own broadcast address. One is usually
     * enough and both are cheap: an access point that drops 255.255.255.255 often still passes the
     * subnet broadcast, and vice versa.
     */
    private fun broadcastAddresses(): List<InetAddress> {
        val result = mutableListOf<InetAddress>()
        runCatching { result += InetAddress.getByName("255.255.255.255") }
        runCatching {
            for (nic in NetworkInterface.getNetworkInterfaces()) {
                if (!nic.isUp || nic.isLoopback) continue
                for (address in nic.interfaceAddresses) {
                    val broadcast = address.broadcast ?: continue
                    if (address.address is Inet4Address) result += broadcast
                }
            }
        }
        return result.distinctBy { it.hostAddress }
    }

    private suspend fun listenLoop(socket: DatagramSocket) {
        val buffer = ByteArray(2048)
        while (running.value) {
            val packet = DatagramPacket(buffer, buffer.size)
            try {
                socket.receive(packet)
            } catch (e: SocketTimeoutException) {
                continue
            } catch (e: IOException) {
                // A closed socket means stop(); anything else is the network hiccuping.
                if (!running.value) return
                say("Объявления не принимаются: ${e.message}")
                delay(1000)
                continue
            }
            val text = String(packet.data, 0, packet.length, Charsets.UTF_8)
            val from = packet.address.hostAddress
            // No address means no way to reach the sender back, which is the whole point.
            if (from == null) continue
            val peer = LanSyncBeacons.decode(text, from) ?: continue
            if (peer.id == deviceId) continue
            synchronized(known) { known[peer.id] = peer to System.currentTimeMillis() }
            publishPeers()
        }
    }

    private suspend fun expireLoop() {
        while (running.value) {
            delay(1000)
            val cutoff = System.currentTimeMillis() - EXPIRY_MS
            synchronized(known) {
                known.entries.removeAll { (id, value) ->
                    !id.startsWith("manual:") && value.second < cutoff
                }
            }
            publishPeers()
        }
    }

    private suspend fun windowLoop() {
        while (running.value) {
            delay(1000)
            val left = _pairingWindowSecondsLeft.value
            if (left > 0) _pairingWindowSecondsLeft.value = left - 1
        }
    }

    private fun publishPeers() {
        val list = synchronized(known) { known.values.map { it.first } }
        _peers.value = list.sortedWith(compareBy({ it.platform == "manual" }, { it.name.lowercase() }))
    }

    // --- serving ---

    private suspend fun acceptLoop(server: ServerSocket) {
        while (running.value) {
            val socket = try {
                server.accept()
            } catch (e: IOException) {
                if (!running.value) return
                say("Приём соединения не удался: ${e.message}")
                continue
            }
            // One request per connection: the client closes as soon as it has its answer, and a
            // peer that opens many connections costs one coroutine each rather than a stuck queue.
            scope.launch(Dispatchers.IO) { serve(socket) }
        }
    }

    private suspend fun serve(socket: Socket) {
        try {
            socket.soTimeout = IO_TIMEOUT_MS
            val request = readRequest(socket)
            if (!request.ok) {
                // 413 is for the two caps; anything else is a request this server cannot read.
                val tooLarge = request.error.contains("too large")
                socket.getOutputStream().write(
                    LanSyncProtocol.buildResponse(
                        if (tooLarge) 413 else 400,
                        error(request.error.ifEmpty { "incomplete request" }),
                    ).toByteArray(Charsets.UTF_8),
                )
                return
            }
            val windowOpen = _pairingWindowSecondsLeft.value > 0
            if (!LanSyncProtocol.isAuthorized(_pairingCode.value, request.code, windowOpen)) {
                say("Отклонён запрос без верного кода")
                socket.getOutputStream().write(
                    LanSyncProtocol.buildResponse(403, error("wrong code")).toByteArray(Charsets.UTF_8),
                )
                return
            }
            val answer = when {
                request.method == "GET" && request.path == "/v1/hello" ->
                    LanSyncProtocol.buildResponse(200, """{"ok":true,"name":${jsonString(deviceName)}}""")
                request.method == "GET" && request.path == "/v1/bundle" -> {
                    val bundle = bundleProvider()
                    if (bundle == null) {
                        LanSyncProtocol.buildResponse(500, error("nothing to send"))
                    } else {
                        say("Отправлен пакет на ${socket.inetAddress.hostAddress}")
                        LanSyncProtocol.buildResponse(200, bundle)
                    }
                }
                request.method == "POST" && request.path == "/v1/bundle" -> {
                    val line = bundleReceiver(request.body)
                    say(line)
                    LanSyncProtocol.buildResponse(200, """{"ok":true}""")
                }
                else -> LanSyncProtocol.buildResponse(404, error("unknown path"))
            }
            socket.getOutputStream().write(answer.toByteArray(Charsets.UTF_8))
        } catch (e: IOException) {
            say("Соединение прервалось: ${e.message}")
        } finally {
            runCatching { socket.close() }
        }
    }

    /**
     * Reads one request: headers first, then exactly the number of body bytes the headers
     * declared. Parsing once to learn the length and then reading to it is what keeps a 16 MB
     * push cheap — re-parsing the whole buffer on every chunk would be quadratic in its size.
     */
    private fun readRequest(socket: Socket): LanSyncRequest {
        val input = socket.getInputStream()
        val buffer = ByteArrayOutputStream()
        val chunk = ByteArray(8192)

        // Phase one: the headers, and with them the size the whole message needs.
        var required = -1L
        while (required < 0) {
            val count = input.read(chunk)
            if (count < 0) return LanSyncRequest(error = "connection closed early")
            buffer.write(chunk, 0, count)
            if (buffer.size() > LanSync.MAX_HEADER_BYTES + LanSync.MAX_BODY_BYTES) {
                return LanSyncRequest(error = "message too large")
            }
            val parsed = LanSyncProtocol.parseRequest(buffer.toByteArray())
            when {
                parsed.error.isNotEmpty() -> return parsed
                parsed.complete -> return parsed
                else -> required = parsed.required
            }
        }

        // Phase two: the body. `buffer.size()` only grows, so this terminates.
        while (buffer.size() < required) {
            val count = input.read(chunk)
            if (count < 0) return LanSyncRequest(error = "connection closed early")
            buffer.write(chunk, 0, count)
            if (buffer.size() > LanSync.MAX_HEADER_BYTES + LanSync.MAX_BODY_BYTES) {
                return LanSyncRequest(error = "message too large")
            }
        }
        return LanSyncProtocol.parseRequest(buffer.toByteArray())
    }

    // --- pulling and pushing ---

    /** Asks [peerId] for its bundle and applies it here. */
    fun pull(peerId: String) {
        scope.launch { runTransfer(peerId, pull = true) }
    }

    /** Sends this phone's bundle to [peerId]. */
    fun push(peerId: String) {
        scope.launch { runTransfer(peerId, pull = false) }
    }

    private suspend fun runTransfer(peerId: String, pull: Boolean) {
        val peer = synchronized(known) { known[peerId]?.first } ?: manual[peerId]
        if (peer == null) {
            say("Устройство не найдено")
            return
        }
        if (remoteCode.isBlank()) {
            say("Введите код с ${peer.name}: без него ${peer.name} ничего не отдаст")
            return
        }
        say(if (pull) "Запрашиваем пакет у ${peer.name}…" else "Отправляем пакет на ${peer.name}…")
        try {
            if (pull) {
                val body = request(peer, "GET", "/v1/bundle", "")
                val line = bundleReceiver(body)
                say(line)
            } else {
                val bundle = bundleProvider() ?: run {
                    say("Отправлять нечего")
                    return
                }
                request(peer, "POST", "/v1/bundle", bundle)
                say("Пакет отправлен на ${peer.name}")
            }
        } catch (e: IOException) {
            say("Не удалось связаться с ${peer.name}: ${e.message}")
        }
    }

    private suspend fun request(peer: LanSyncPeer, method: String, path: String, body: String): String =
        withContext(Dispatchers.IO) {
            val raw = LanSyncProtocol.buildRequest(method, path, remoteCode, body)
            Socket().use { socket ->
                socket.connect(InetSocketAddress(peer.host, peer.port), CONNECT_TIMEOUT_MS)
                socket.soTimeout = IO_TIMEOUT_MS
                socket.getOutputStream().apply {
                    write(raw.toByteArray(Charsets.UTF_8))
                    flush()
                }
                // `Connection: close`, so the answer ends when the peer closes; reading to EOF is
                // what makes Content-Length optional here.
                val text = socket.getInputStream().readBytesLimited(LanSync.MAX_BODY_BYTES + LanSync.MAX_HEADER_BYTES)
                val response = LanSyncProtocol.parseResponse(text)
                if (!response.ok) throw IOException(response.error)
                if (response.status != 200) {
                    throw IOException("HTTP ${response.status}: ${response.body.take(200)}")
                }
                response.body
            }
        }

    private fun say(line: String) {
        _log.tryEmit(line)
    }

    /** Minimal JSON string literal, so a device name with a quote in it cannot break the reply. */
    private fun jsonString(value: String): String {
        val out = StringBuilder("\"")
        for (c in value) {
            when (c) {
                '"' -> out.append("\\\"")
                '\\' -> out.append("\\\\")
                '\n' -> out.append("\\n")
                '\r' -> out.append("\\r")
                '\t' -> out.append("\\t")
                else -> if (c < ' ') out.append("\\u%04x".format(c.code)) else out.append(c)
            }
        }
        return out.append('"').toString()
    }

    private fun error(message: String): String = """{"error":${jsonString(message)}}"""

    private companion object {
        /** A beacon is sent every 2 s; three missed ones and the device is gone. */
        const val EXPIRY_MS = 12_000L
        const val CONNECT_TIMEOUT_MS = 5_000
        const val IO_TIMEOUT_MS = 20_000
    }
}

/** Reads up to [limit] bytes, or fails — used so a hostile peer cannot exhaust the phone's memory. */
private fun java.io.InputStream.readBytesLimited(limit: Int): String {
    val out = java.io.ByteArrayOutputStream()
    val buffer = ByteArray(8192)
    while (true) {
        val count = read(buffer)
        if (count < 0) break
        if (out.size() + count > limit) throw IOException("answer exceeds $limit bytes")
        out.write(buffer, 0, count)
    }
    return out.toString(Charsets.UTF_8.name())
}
