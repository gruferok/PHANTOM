// PHANTOM LAN sync, v1 — the desktop end of the transport.

#include "include/sync/LanSyncService.h"

#include "include/sync/LanSyncProtocol.h"

#include <QDateTime>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>

#include <algorithm>

namespace {
    // Beacons are cheap and lossy, so they are repeated well inside the expiry
    // window: two missed ones in a row still leave the peer listed.
    constexpr int kBeaconIntervalMs = 2000;
    constexpr qint64 kPeerExpiryMs = 12000;

    // A peer that opens a socket and says nothing must not hold a slot forever.
    constexpr int kConnectionTimeoutMs = 15000;

    // A pairing window is minutes, not hours: it exists to spare one pairing, and
    // whatever is left of it is shown in the dialog.
    constexpr int kMaxPairingWindowSeconds = 600;

    constexpr char kPlatform[] = "pc";

    QString hostName() {
        auto name = QSysInfo::machineHostName().trimmed();
        if (name.isEmpty()) name = QStringLiteral("PHANTOM on this PC");
        return name.left(64);
    }

    QByteArray compactJson(const QJsonObject &object) {
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }

    QJsonObject errorJson(const QString &message) {
        return QJsonObject{{"ok", false}, {"error", message}};
    }
} // namespace

namespace Sync {
    LanSyncService::LanSyncService(QObject *parent) : QObject(parent) {
        selfId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        deviceName_ = hostName();
        pairingCode_ = QString::fromStdString(LanSync::GeneratePairingCode());

        // Incremented, not started: the timers only make sense while running.
        beaconTimer_ = new QTimer(this);
        beaconTimer_->setInterval(kBeaconIntervalMs);
        connect(beaconTimer_, &QTimer::timeout, this, &LanSyncService::onBeaconTick);

        expiryTimer_ = new QTimer(this);
        expiryTimer_->setInterval(kBeaconIntervalMs);
        connect(expiryTimer_, &QTimer::timeout, this, [this] {
            expirePeers();
            if (pairingWindowUntil_ != 0 && QDateTime::currentMSecsSinceEpoch() >= pairingWindowUntil_) {
                pairingWindowUntil_ = 0;
                emit pairingWindowChanged(false);
                emit info(tr("The pairing window closed."));
            } else if (pairingWindowUntil_ != 0) {
                // Keeps the countdown in the dialog honest without a timer of its own.
                emit pairingWindowChanged(true);
            }
        });
    }

    LanSyncService::~LanSyncService() { stop(); }

    bool LanSyncService::start(QString *error) {
        if (isRunning()) return true;

        // The UDP side first: without it nobody finds this device, which is the
        // whole point, so a port that cannot be shared is reported rather than
        // half-working.
        beacon_ = new QUdpSocket(this);
        bool bound = beacon_->bind(QHostAddress::AnyIPv4, static_cast<quint16>(LanSync::kDefaultUdpPort),
                                   QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
        if (!bound) {
            const auto reason = beacon_->errorString();
            delete beacon_;
            beacon_ = nullptr;
            if (error != nullptr)
                *error = tr("The discovery port %1 is taken (%2). Another PHANTOM on this PC may "
                            "already be syncing.")
                             .arg(LanSync::kDefaultUdpPort)
                             .arg(reason);
            return false;
        }
        connect(beacon_, &QUdpSocket::readyRead, this, &LanSyncService::onDatagrams);

        server_ = new QTcpServer(this);
        if (!server_->listen(QHostAddress::AnyIPv4, 0)) {
            const auto reason = server_->errorString();
            delete server_;
            server_ = nullptr;
            delete beacon_;
            beacon_ = nullptr;
            if (error != nullptr)
                *error = tr("Could not open a port for the sync endpoint: %1").arg(reason);
            return false;
        }
        connect(server_, &QTcpServer::newConnection, this, &LanSyncService::onNewConnection);

        pairingCode_ = QString::fromStdString(LanSync::GeneratePairingCode());
        peers_.clear();
        beaconTimer_->start();
        expiryTimer_->start();
        sendBeacon();
        emit peersChanged();
        return true;
    }

    void LanSyncService::stop() {
        // Set before the sockets go: aborting them raises disconnected(), and that
        // must not be reported as a transfer the user lost.
        stopping_ = true;
        beaconTimer_->stop();
        expiryTimer_->stop();

        for (auto *socket : sockets_.keys()) {
            socket->abort();
            socket->deleteLater();
        }
        sockets_.clear();

        if (server_ != nullptr) {
            server_->close();
            server_->deleteLater();
            server_ = nullptr;
        }
        if (beacon_ != nullptr) {
            beacon_->close();
            beacon_->deleteLater();
            beacon_ = nullptr;
        }

        const bool hadWindow = pairingWindowUntil_ != 0;
        pairingWindowUntil_ = 0;
        const bool hadPeers = !peers_.isEmpty();
        peers_.clear();
        if (hadWindow) emit pairingWindowChanged(false);
        if (hadPeers) emit peersChanged();
        stopping_ = false;
    }

    bool LanSyncService::isRunning() const { return server_ != nullptr && server_->isListening(); }

    QString LanSyncService::deviceName() const { return deviceName_; }

    void LanSyncService::setDeviceName(const QString &name) {
        const auto trimmed = name.trimmed().left(64);
        if (trimmed.isEmpty() || trimmed == deviceName_) return;
        deviceName_ = trimmed;
        // Said at once rather than at the next tick, so the other device's list
        // renames while the user is looking at it.
        sendBeacon();
        emit deviceNameChanged(deviceName_);
    }

    void LanSyncService::regenerateCode() {
        pairingCode_ = QString::fromStdString(LanSync::GeneratePairingCode());
        emit info(tr("A new pairing code was generated."));
    }

    quint16 LanSyncService::tcpPort() const {
        return server_ != nullptr ? server_->serverPort() : 0;
    }

    void LanSyncService::setRemoteCode(const QString &code) {
        remoteCode_ = QString::fromStdString(LanSync::SanitizeCode(code.toStdString()));
    }

    void LanSyncService::openPairingWindow(const int seconds) {
        const int bounded = qBound(0, seconds, kMaxPairingWindowSeconds);
        pairingWindowUntil_ = bounded == 0
                                  ? 0
                                  : QDateTime::currentMSecsSinceEpoch() + bounded * 1000LL;
        emit pairingWindowChanged(pairingWindowUntil_ != 0);
        emit info(pairingWindowUntil_ != 0
                      ? tr("Pairing window open for %1 s: any device on this network may sync.")
                            .arg(bounded)
                      : tr("Pairing window closed."));
    }

    bool LanSyncService::pairingWindowOpen() const {
        return pairingWindowUntil_ != 0 && QDateTime::currentMSecsSinceEpoch() < pairingWindowUntil_;
    }

    int LanSyncService::pairingWindowSecondsLeft() const {
        if (!pairingWindowOpen()) return 0;
        const auto left = pairingWindowUntil_ - QDateTime::currentMSecsSinceEpoch();
        return static_cast<int>((left + 999) / 1000);
    }

    void LanSyncService::setBundleProvider(std::function<QJsonObject()> provider) {
        provider_ = std::move(provider);
    }

    void LanSyncService::setBundleReceiver(std::function<QString(const QJsonObject &)> receiver) {
        receiver_ = std::move(receiver);
    }

    QList<PeerInfo> LanSyncService::peers() const {
        auto list = peers_.values();
        std::sort(list.begin(), list.end(), [](const PeerInfo &a, const PeerInfo &b) {
            if (a.name != b.name) return a.name.localeAwareCompare(b.name) < 0;
            return a.id < b.id;
        });
        return list;
    }

    QString LanSyncService::addPeerByAddress(const QString &host, const quint16 port,
                                             const QString &name) {
        const QHostAddress address(host.trimmed());
        if (address.isNull() || port == 0) return {};
        // A manual entry outlives the expiry timer on purpose: it was typed in, so
        // it is not something to forget after twelve seconds of silence. It is
        // removed when the service stops.
        PeerInfo peer;
        peer.id = QStringLiteral("manual:%1:%2").arg(address.toString()).arg(port);
        peer.name = name.isEmpty() ? QStringLiteral("%1:%2").arg(address.toString()).arg(port) : name;
        peer.platform = QStringLiteral("manual");
        peer.host = address.toString();
        peer.port = port;
        peer.version = LanSync::kProtocolVersion;
        // Dated now like any other peer; expirePeers skips the "manual:" prefix
        // instead of relying on a timestamp that would eventually be stale anyway.
        peer.lastSeen = QDateTime::currentMSecsSinceEpoch();
        const bool isNew = !peers_.contains(peer.id);
        peers_.insert(peer.id, peer);
        if (isNew) emit peersChanged();
        return peer.id;
    }

    void LanSyncService::onBeaconTick() { sendBeacon(); }

    void LanSyncService::sendBeacon() {
        if (beacon_ == nullptr) return;

        QJsonObject beacon{
            {"app", QString::fromLatin1(LanSync::kAppTag)},
            {"v", LanSync::kProtocolVersion},
            {"id", selfId_},
            {"name", deviceName_},
            {"platform", QString::fromLatin1(kPlatform)},
            {"port", static_cast<int>(tcpPort())},
        };
        // Deliberately no pairing code: a beacon is readable by anything on the
        // network, and the code is the one thing that must not be.
        // Beacon на каждый интерфейс отдельно: нет единого глобального
        // широковещательного адреса, на который ориентируются все хосты в сети.
        for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
            if (!(iface.flags() & QNetworkInterface::IsUp)) continue;
            if (iface.flags() & QNetworkInterface::IsLoopBack) continue;
            for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
                const QHostAddress bcast = entry.broadcast();
                if (!bcast.isNull() && bcast.protocol() == QAbstractSocket::IPv4Protocol) {
                    beacon_->writeDatagram(compactJson(beacon), bcast,
                                           static_cast<quint16>(LanSync::kDefaultUdpPort));
                }
            }
        }
    }

    void LanSyncService::onDatagrams() {
        while (beacon_ != nullptr && beacon_->hasPendingDatagrams()) {
            QByteArray datagram;
            datagram.resize(static_cast<int>(beacon_->pendingDatagramSize()));
            QHostAddress sender;
            quint16 senderPort = 0;
            const auto read = beacon_->readDatagram(datagram.data(), datagram.size(), &sender, &senderPort);
            if (read <= 0) continue;

            QJsonParseError parseError{};
            const auto document = QJsonDocument::fromJson(datagram, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) continue;
            const auto object = document.object();
            if (object.value("app").toString() != QLatin1String(LanSync::kAppTag)) continue;

            const auto id = object.value("id").toString();
            const int port = object.value("port").toInt(0);
            // Our own beacon comes back on the broadcast address; a beacon with no
            // usable port or identity is not something to list.
            if (id.isEmpty() || id == selfId_) continue;
            if (port <= 0 || port > 65535) continue;
            // A peer from another protocol version is still listed: the transport
            // version only guards the framing, and refusing to show it would hide
            // the update the user needs to make.
            PeerInfo peer;
            peer.id = id;
            peer.name = object.value("name").toString(QStringLiteral("PHANTOM"));
            peer.platform = object.value("platform").toString();
            peer.host = sender.toString();
            peer.port = static_cast<quint16>(port);
            peer.version = object.value("v").toInt(0);
            peer.lastSeen = QDateTime::currentMSecsSinceEpoch();

            const bool isNew = !peers_.contains(id);
            const auto previousName = isNew ? QString() : peers_.value(id).name;
            const bool renamed = !isNew && previousName != peer.name;
            peers_.insert(id, peer);
            if (isNew || renamed) {
                // Both names are read before the insert above, or the line would
                // say a device is now called what it was already called.
                emit info(isNew ? tr("%1 appeared on the network.").arg(peer.name)
                                : tr("%1 is now called %2.").arg(previousName, peer.name));
                emit peersChanged();
            }
        }
    }

    void LanSyncService::expirePeers() {
        const auto now = QDateTime::currentMSecsSinceEpoch();
        bool removed = false;
        for (auto it = peers_.begin(); it != peers_.end();) {
            // A peer that was typed in is not subject to expiry; see
            // addPeerByAddress.
            if (it.value().id.startsWith(QLatin1String("manual:"))) {
                ++it;
                continue;
            }
            if (now - it.value().lastSeen > kPeerExpiryMs) {
                emit info(tr("%1 left the network.").arg(it.value().name));
                it = peers_.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        if (removed) emit peersChanged();
    }

    QJsonObject LanSyncService::helloJson() const {
        return QJsonObject{
            {"app", QString::fromLatin1(LanSync::kAppTag)},
            {"v", LanSync::kProtocolVersion},
            {"id", selfId_},
            {"name", deviceName_},
            {"platform", QString::fromLatin1(kPlatform)},
            {"code_required", !pairingWindowOpen()},
        };
    }

    void LanSyncService::armIdleTimer(QTcpSocket *socket, Connection &connection) {
        if (connection.idle == nullptr) {
            // Parented to the socket: the clock dies with the connection it watches.
            connection.idle = new QTimer(socket);
            connection.idle->setSingleShot(true);
            connection.idle->setInterval(kConnectionTimeoutMs);
            connect(connection.idle, &QTimer::timeout, this, [this, socket] { onIdleTimeout(socket); });
        }
        connection.lastActivity = QDateTime::currentMSecsSinceEpoch();
        connection.idle->start();
    }

    void LanSyncService::stopIdleTimer(Connection &connection) {
        if (connection.idle != nullptr) connection.idle->stop();
    }

    void LanSyncService::onIdleTimeout(QTcpSocket *socket) {
        const auto it = sockets_.find(socket);
        if (it == sockets_.end()) return;
        const bool wasClient = it->kind != Connection::Kind::Server;
        const auto peerId = it->peerId;
        abandon(socket);
        if (wasClient) finishClient(peerId, false, tr("The other device stopped answering."));
    }

    void LanSyncService::onNewConnection() {
        while (server_ != nullptr && server_->hasPendingConnections()) {
            auto *socket = server_->nextPendingConnection();
            if (socket == nullptr) return;

            auto &stored = sockets_[socket];
            stored.kind = Connection::Kind::Server;
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] { onDisconnected(socket); });
            // A peer that connects and then goes quiet is dropped rather than kept;
            // one that is still sending, however slowly, is left alone.
            armIdleTimer(socket, stored);
        }
    }

    void LanSyncService::onReadyRead(QTcpSocket *socket) {
        auto it = sockets_.find(socket);
        if (it == sockets_.end()) {
            socket->abort();
            return;
        }

        it->buffer += socket->readAll();
        // Any byte that arrives resets the idle clock: a bundle arriving over a weak
        // link is slow, not dead.
        armIdleTimer(socket, *it);
        if (it->buffer.size() > static_cast<qint64>(LanSync::kMaxHeaderBytes + LanSync::kMaxBodyBytes)) {
            it->answered = true;
            stopIdleTimer(*it);
            socket->write(QByteArray::fromStdString(LanSync::BuildResponse(
                LanSync::Status::PayloadTooLarge, compactJson(errorJson(tr("That message is too large."))).toStdString())));
            socket->disconnectFromHost();
            return;
        }

        if (it->kind != Connection::Kind::Server) {
            // A client connection answers when the peer closes; nothing to parse
            // mid-flight except the cap above.
            return;
        }
        handleServerConnection(socket, *it);
    }

    void LanSyncService::handleServerConnection(QTcpSocket *socket, Connection &connection) {
        if (connection.answered) return;

        const auto request =
            LanSync::ParseRequest(connection.buffer.toStdString());
        if (!request.error.empty()) {
            socket->write(QByteArray::fromStdString(LanSync::BuildResponse(
                LanSync::Status::BadRequest, compactJson(errorJson(QString::fromStdString(request.error))).toStdString())));
            connection.answered = true;
            socket->disconnectFromHost();
            return;
        }
        if (!request.complete) return; // still arriving

        connection.answered = true;

        const auto answer = [this, socket, &connection](const LanSync::Status status,
                                                        const QJsonObject &body) {
            socket->write(QByteArray::fromStdString(
                LanSync::BuildResponse(status, compactJson(body).toStdString())));
            // Nothing more is expected from this peer; the clock would only abort the
            // socket while the answer is still on its way out.
            stopIdleTimer(connection);
            socket->disconnectFromHost();
        };

        const auto path = QString::fromStdString(request.path);

        // /v1/hello answers without the code on purpose: it carries only what the
        // beacons already broadcast, and it is how a peer confirms it reached the
        // device the list named.
        if (path == QLatin1String("/v1/hello")) {
            if (request.method != "GET") {
                answer(LanSync::Status::BadRequest, errorJson(tr("Only GET is accepted here.")));
                return;
            }
            answer(LanSync::Status::Ok, helloJson());
            return;
        }

        if (path != QLatin1String("/v1/bundle")) {
            answer(LanSync::Status::NotFound, errorJson(tr("No such endpoint.")));
            return;
        }

        if (!LanSync::IsAuthorized(pairingCode_.toStdString(), request.code, pairingWindowOpen())) {
            emit info(tr("Refused a sync request from %1: wrong pairing code.").arg(socket->peerAddress().toString()));
            answer(LanSync::Status::Forbidden,
                   errorJson(tr("Wrong pairing code: the code shown on the other device is required, "
                                "or press \"Allow\" on this one.")));
            return;
        }

        if (request.method == "GET") {
            if (!provider_) {
                answer(LanSync::Status::ServerError, errorJson(tr("This device has nothing to send.")));
                return;
            }
            const auto bundle = provider_();
            if (bundle.isEmpty()) {
                answer(LanSync::Status::ServerError, errorJson(tr("The bundle could not be built.")));
                return;
            }
            emit info(tr("Sent the bundle to %1.").arg(socket->peerAddress().toString()));
            answer(LanSync::Status::Ok, bundle);
            return;
        }

        // POST: a peer pushing its bundle at us.
        QJsonParseError parseError{};
        const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(request.body), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            answer(LanSync::Status::BadRequest, errorJson(tr("The bundle is not valid JSON.")));
            return;
        }
        if (!receiver_) {
            answer(LanSync::Status::ServerError, errorJson(tr("This device does not accept bundles.")));
            return;
        }
        const auto failure = receiver_(document.object());
        if (!failure.isEmpty()) {
            answer(LanSync::Status::BadRequest, errorJson(failure));
            return;
        }
        emit info(tr("Received a bundle from %1.").arg(socket->peerAddress().toString()));
        answer(LanSync::Status::Ok, QJsonObject{{"ok", true}});
    }

    void LanSyncService::onDisconnected(QTcpSocket *socket) {
        const auto it = sockets_.find(socket);
        if (it == sockets_.end()) {
            socket->deleteLater();
            return;
        }
        const auto connection = *it;
        sockets_.erase(it);
        socket->deleteLater();

        if (stopping_) return;

        // A server connection answered already or was dropped by its own timeout;
        // either way there is no outcome for the dialog here.
        if (connection.kind == Connection::Kind::Server) return;

        // A client connection is finished when the peer closes it: everything it
        // said is in the buffer.
        const auto response = LanSync::ParseResponse(connection.buffer.toStdString());
        if (!response.ok) {
            finishClient(connection.peerId, false,
                         tr("The other device answered nothing usable (%1).")
                             .arg(QString::fromStdString(response.error)));
            return;
        }
        if (response.status != static_cast<int>(LanSync::Status::Ok)) {
            const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(response.body));
            const auto reason = document.isObject()
                                    ? document.object().value("error").toString()
                                    : QString::fromStdString(response.body).left(200);
            finishClient(connection.peerId, false,
                         reason.isEmpty()
                             ? tr("The other device refused the request (HTTP %1).").arg(response.status)
                             : reason);
            return;
        }

        if (connection.kind == Connection::Kind::Push) {
            finishClient(connection.peerId, true, tr("Sent."));
            return;
        }

        QJsonParseError parseError{};
        const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(response.body), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            finishClient(connection.peerId, false, tr("The bundle it sent is not valid JSON."));
            return;
        }
        if (!receiver_) {
            finishClient(connection.peerId, false, tr("This device does not accept bundles."));
            return;
        }
        const auto failure = receiver_(document.object());
        finishClient(connection.peerId, failure.isEmpty(), failure.isEmpty() ? tr("Received.") : failure);
    }

    void LanSyncService::abandon(QTcpSocket *socket) {
        // Taken out of the map first: abort() emits disconnected, and a second
        // report for a socket the caller already reported on would show the same
        // failure twice in the dialog.
        sockets_.remove(socket);
        socket->abort();
        socket->deleteLater();
    }

    void LanSyncService::finishClient(const QString &peerId, const bool ok, const QString &summary) {
        emit info(ok ? tr("Sync finished: %1").arg(summary) : tr("Sync failed: %1").arg(summary));
        emit transferFinished(peerId, ok, summary);
    }

    void LanSyncService::pull(const QString &peerId) {
        const auto peer = peers_.value(peerId);
        if (peer.id.isEmpty()) {
            emit transferFinished(peerId, false, tr("That device is no longer on the network."));
            return;
        }
        auto *socket = new QTcpSocket(this);
        Connection connection;
        connection.kind = Connection::Kind::Pull;
        connection.peerId = peerId;
        sockets_.insert(socket, connection);

        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] { onDisconnected(socket); });
        connect(socket, &QTcpSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError) {
            // Reported through the same path a refusal takes, so the dialog has
            // one place to show an outcome.
            const auto state = sockets_.find(socket);
            if (state == sockets_.end()) return;
            const auto peerId = state->peerId;
            const auto reason = socket->errorString();
            abandon(socket);
            finishClient(peerId, false, reason);
        });

        // Never waited on: a peer that does not answer must not freeze the window.
        // The request goes out when the socket says it is connected, and the
        // timeout below covers the peer that never answers at all.
        const QByteArray request = QByteArray::fromStdString(
            LanSync::BuildRequest("GET", "/v1/bundle", remoteCode_.toStdString(), {}));
        connect(socket, &QTcpSocket::connected, this, [socket, request] {
            socket->write(request);
            socket->flush();
        });
        armIdleTimer(socket, sockets_[socket]);

        emit info(tr("Asking %1 for its bundle…").arg(peer.name));
        socket->connectToHost(peer.host, peer.port);
    }

    void LanSyncService::push(const QString &peerId) {
        const auto peer = peers_.value(peerId);
        if (peer.id.isEmpty()) {
            emit transferFinished(peerId, false, tr("That device is no longer on the network."));
            return;
        }
        if (!provider_) {
            emit transferFinished(peerId, false, tr("This device has nothing to send."));
            return;
        }
        const auto bundle = provider_();
        if (bundle.isEmpty()) {
            emit transferFinished(peerId, false, tr("The bundle could not be built."));
            return;
        }

        auto *socket = new QTcpSocket(this);
        Connection connection;
        connection.kind = Connection::Kind::Push;
        connection.peerId = peerId;
        sockets_.insert(socket, connection);

        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] { onDisconnected(socket); });
        connect(socket, &QTcpSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError) {
            const auto state = sockets_.find(socket);
            if (state == sockets_.end()) return;
            const auto peerId = state->peerId;
            const auto reason = socket->errorString();
            abandon(socket);
            finishClient(peerId, false, reason);
        });

        const QByteArray request = QByteArray::fromStdString(LanSync::BuildRequest(
            "POST", "/v1/bundle", remoteCode_.toStdString(),
            QString::fromUtf8(compactJson(bundle)).toStdString()));
        connect(socket, &QTcpSocket::connected, this, [socket, request] {
            socket->write(request);
            socket->flush();
        });
        armIdleTimer(socket, sockets_[socket]);

        emit info(tr("Sending the bundle to %1…").arg(peer.name));
        socket->connectToHost(peer.host, peer.port);
    }

} // namespace Sync
