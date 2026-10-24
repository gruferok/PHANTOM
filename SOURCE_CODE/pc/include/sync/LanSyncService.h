#pragma once

// PHANTOM LAN sync, v1 — the desktop end of the transport.
//
// Announces this instance over UDP, answers bundle requests over TCP, and talks
// to the peers it hears from. Everything here is Qt plumbing around
// LanSyncProtocol (framing, authorization, size caps) and Configs::Export /
// Configs::Import (the payload itself), so no rule about the wire lives twice.
//
// The user-facing model, and the reason the code exists at all: two devices on
// one local network, nothing typed in between, no cloud. One of them shows a
// six-digit code; the other presents it, or the first one presses "allow for two
// minutes" and no code is needed at all. Either side may pull or push.

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;
class QTimer;

namespace Sync {
    // One device on the network, as its beacons describe it.
    struct PeerInfo {
        QString id;       // random per launch (see selfId_); a restart makes a new one
        QString name;     // device name, shown in the list
        QString platform; // "pc" or "android"
        QString host;     // address the beacon arrived from
        quint16 port = 0; // TCP port its bundle endpoint listens on
        int version = 0;  // LanSync::kProtocolVersion on that side
        qint64 lastSeen = 0; // milliseconds since the epoch
    };

    class LanSyncService : public QObject {
        Q_OBJECT

    public:
        explicit LanSyncService(QObject *parent = nullptr);
        ~LanSyncService() override;

        // Opens the TCP endpoint and starts beaconing. False when the UDP port is
        // taken by something that is not us — the TCP side alone would still work
        // for anyone who typed the address, but the point is to be found.
        bool start(QString *error = nullptr);
        void stop();
        [[nodiscard]] bool isRunning() const;

        // What peers see. Defaults to the machine's hostname; the dialog may change
        // it, and its owner persists the change (settingsRepo->lan_sync_name).
        [[nodiscard]] QString deviceName() const;
        void setDeviceName(const QString &name);
        [[nodiscard]] QString selfId() const { return selfId_; }

        // The code this device requires from anyone asking for its bundle.
        // Regenerated on every start and on `regenerateCode()`.
        [[nodiscard]] QString pairingCode() const { return pairingCode_; }
        void regenerateCode();
        [[nodiscard]] quint16 tcpPort() const;

        // The code this device presents to the peer it talks to. Empty means "I
        // expect that peer to have its pairing window open".
        void setRemoteCode(const QString &code);
        [[nodiscard]] QString remoteCode() const { return remoteCode_; }

        // Lets every request through for `seconds`, with or without a code. The
        // second way to pair, for a phone whose keyboard is a nuisance; the window
        // closes on its own so "allow" cannot be left on by accident.
        void openPairingWindow(int seconds);
        [[nodiscard]] bool pairingWindowOpen() const;
        [[nodiscard]] int pairingWindowSecondsLeft() const;

        // The bundle this device hands out, and what it does with one it receives.
        // Both run in the GUI thread — the sockets live in the same event loop the
        // window does — so they may touch the repositories directly. The receiver
        // returns an empty string on success and a reason otherwise.
        void setBundleProvider(std::function<QJsonObject()> provider);
        void setBundleReceiver(std::function<QString(const QJsonObject &)> receiver);

        [[nodiscard]] QList<PeerInfo> peers() const;

        // Adds a device by address, for the networks where broadcast does not
        // travel: many access points isolate clients from each other, and a sync
        // that only works on some routers would fail for reasons invisible from
        // here. Returns the peer id to pass to pull()/push(), or an empty string
        // when the address is not usable.
        QString addPeerByAddress(const QString &host, quint16 port, const QString &name = {});

        // Ask the peer for its bundle and import it, or send ours to the peer.
        // Both are asynchronous and answer with transferFinished().
        void pull(const QString &peerId);
        void push(const QString &peerId);

    signals:
        void peersChanged();
        // The user renamed this device in the dialog; the settings live outside
        // the service, so it says so and lets its owner persist it.
        void deviceNameChanged(const QString &name);
        void pairingWindowChanged(bool open);
        void info(const QString &line);
        // `summary` is a sentence for the dialog; `ok` says which way it went.
        void transferFinished(const QString &peerId, bool ok, const QString &summary);

    private:
        // One open socket, whichever side opened it. A server connection answers
        // one request and is closed; a client connection is a pull or a push in
        // flight, and its peer id is what transferFinished reports.
        struct Connection {
            enum class Kind { Server, Pull, Push };
            Kind kind = Kind::Server;
            QString peerId;
            QByteArray buffer;
            bool answered = false;
            // Restarted on every chunk that arrives. A stopped clock (rather than
            // a total budget) is what makes a slow-but-alive peer distinguishable
            // from a dead one: a bundle over a weak Wi-Fi link is not a failure.
            QTimer *idle = nullptr;
            // Last time this socket said anything, so the idle timer only has to
            // be restarted when reading actually moved.
            qint64 lastActivity = 0;
        };

        void onBeaconTick();
        void onDatagrams();
        void onNewConnection();
        void onReadyRead(QTcpSocket *socket);
        void onDisconnected(QTcpSocket *socket);
        void handleServerConnection(QTcpSocket *socket, Connection &connection);
        void sendBeacon();
        void expirePeers();
        [[nodiscard]] QJsonObject helloJson() const;
        // Reports an outcome once, whoever noticed it first.
        void finishClient(const QString &peerId, bool ok, const QString &summary);
        // Drops a client socket without reporting, for the paths that report
        // on their own.
        void abandon(QTcpSocket *socket);
        // (Re)starts a connection's idle clock: armed when the socket opens, pushed
        // back on every chunk that arrives, stopped once nothing more is expected.
        void armIdleTimer(QTcpSocket *socket, Connection &connection);
        void stopIdleTimer(Connection &connection);
        void onIdleTimeout(QTcpSocket *socket);

        std::function<QJsonObject()> provider_;
        std::function<QString(const QJsonObject &)> receiver_;

        QTcpServer *server_ = nullptr;
        QUdpSocket *beacon_ = nullptr;
        QTimer *beaconTimer_ = nullptr;
        QTimer *expiryTimer_ = nullptr;

        // True between stop() and the next start(): a socket torn down on purpose
        // must not report the abort it causes as a failed transfer.
        bool stopping_ = false;

        QString selfId_;
        QString deviceName_;
        QString pairingCode_;
        QString remoteCode_;

        qint64 pairingWindowUntil_ = 0; // ms since the epoch; 0 = closed

        QHash<QString, PeerInfo> peers_;         // keyed by instance id
        QHash<QTcpSocket *, Connection> sockets_;
    };
} // namespace Sync
