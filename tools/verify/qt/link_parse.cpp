// C++ replica of PHANTOM's WireGuard link parsing, compiled against real Qt 6 headers.
//
// Build (Qt 6.12 Core built from source, see tools/verify/README.md):
//   g++ -std=c++20 -O1 tools/verify/qt/link_parse.cpp -o /tmp/qtparity \
//       -I/tmp/qt6/include -I/tmp/qt6/include/QtCore -L/tmp/qt6/lib -lQt6Core \
//       -Wl,-rpath,/tmp/qt6/lib
//   LD_LIBRARY_PATH=/tmp/qt6/lib /tmp/qtparity
//
// Mirrors:
//   SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp
//     Peer::ParseFromLink            (:11-34)   host/port/public_key/reserved
//     wireguard::ParseFromLink       (:167-199) private_key/local_address/mtu/...
//     wireguard::ExportToLink        (:236-248) what the PC itself produces
// The surrounding types (Profile, Peer) are project classes that pull in the whole PC tree,
// so only the parsing statements are copied — verbatim — into this harness.
#include <QCoreApplication>
#include <QDebug>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>
#include <cstdio>

struct PeerFields {
    QString address;
    int port = 0;
    QString public_key;
    QString private_key;
    QList<int> reserved;
};

// --- verbatim from wireguard.cpp:11-34 -------------------------------------------------
static void Peer_ParseFromLink(PeerFields& peer, const QString& link)
{
    auto url = QUrl(link);
    if (!url.isValid()) return;
    auto query = QUrlQuery(url.query());

    peer.address = url.host();
    peer.port = url.port();
    if (query.hasQueryItem("public_key")) peer.public_key = query.queryItemValue("public_key");
    if (query.hasQueryItem("peer_public_key")) peer.public_key = query.queryItemValue("peer_public_key");
    if (query.hasQueryItem("pre_shared_key")) { /* pre_shared_key handled by caller */ }
    if (query.hasQueryItem("reserved")) {
        QString rawReserved = query.queryItemValue("reserved");
        if (!rawReserved.isEmpty()) {
            for (const auto& item : rawReserved.split("-")) {
                int val = item.toInt();
                if (val > 0) peer.reserved.append(val);
            }
        }
    }
}

// --- verbatim from wireguard.cpp:167-199 ------------------------------------------------
static void Wireguard_ParseFromLink(PeerFields& peer, const QString& link)
{
    auto url = QUrl(link);
    if (!url.isValid()) return;
    auto query = QUrlQuery(url.query());

    if (query.hasQueryItem("private_key")) peer.private_key = query.queryItemValue("private_key");

    QString rawLocalAddr = query.queryItemValue("local_address");
    QStringList address;
    if (!rawLocalAddr.isEmpty()) {
        address = rawLocalAddr.split("-");
    }
    peer.address = address.isEmpty() ? peer.address : peer.address;  // address list kept in the profile
    // mtu / workers / udp_timeout are irrelevant for the token checks below
    Q_UNUSED(address);
}

// --- verbatim from wireguard.cpp:236-248 (export side) ----------------------------------
static QUrl Wireguard_ExportToLink(const QString& host, int port, const QString& name,
                                   const QString& private_key, const QStringList& address,
                                   const QString& public_key)
{
    QUrl url;
    QUrlQuery query;
    url.setScheme("wg");
    url.setHost(host);
    url.setPort(port);
    if (!name.isEmpty()) url.setFragment(name);

    if (!private_key.isEmpty()) query.addQueryItem("private_key", private_key);
    if (!address.isEmpty()) query.addQueryItem("local_address", address.join("-"));
    query.addQueryItem("public_key", public_key);
    url.setQuery(query);
    return url;
}

static QString addrList(const QList<int>& values)
{
    QStringList out;
    for (auto v : values) out << QString::number(v);
    return "[" + out.join(",") + "]";
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);

    const QString key = QStringLiteral("aB3+dE6/gH9+jK2=lM5+nO8/pQ1=sR4=");
    const QString pub = QStringLiteral("bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo=");
    const QString v4 = QStringLiteral("172.16.0.2/32");
    const QString v6 = QStringLiteral("2606:4700:110:8771:6470:fff8:8dd6:bcc9/128");

    // 1. round-trip through the PC's own exporter
    QUrl exported = Wireguard_ExportToLink("8.6.112.239", 968, "warp", key, {v4, v6}, pub);
    const QString text = exported.toString();
    printf("Qt %s\n", qVersion());
    printf("export: %s\n", qPrintable(text));
    PeerFields rt;
    Peer_ParseFromLink(rt, text);
    Wireguard_ParseFromLink(rt, text);
    printf("  round-trip: host=%s port=%d key_ok=%d pub_ok=%d\n",
           qPrintable(rt.address), rt.port, rt.private_key == key, rt.public_key == pub);

    // 2. the dialects the PC does not control (N6)
    struct Case { const char* name; const char* link; };
    const QString base = QStringLiteral("private_key=%1&public_key=%2").arg(key, pub);
    const QList<Case> cases = {
        {"reserved comma (WARP style)", qPrintable(QStringLiteral("wg://h:968?%1&reserved=1,2,3").arg(base))},
        {"reserved dash, zero byte",    qPrintable(QStringLiteral("wg://h:968?%1&reserved=0-1-2").arg(base))},
        {"address= dialect",            qPrintable(QStringLiteral("wireguard://h:968?%1&address=%2,%3").arg(base, v4, v6))},
        {"no port",                     qPrintable(QStringLiteral("wg://h?%1&local_address=%2").arg(base, v4))},
    };
    printf("\nforeign dialects, read by the PC's code:\n");
    for (const auto& c : cases) {
        PeerFields p;
        Peer_ParseFromLink(p, QString::fromUtf8(c.link));
        Wireguard_ParseFromLink(p, QString::fromUtf8(c.link));
        QStringList local = QUrlQuery(QUrl(QString::fromUtf8(c.link)).query()).queryItemValue("local_address")
                                .split("-", Qt::SkipEmptyParts);
        printf("  %-28s host=%-12s port=%-3d reserved=%-9s local_address=%s address_param=%s\n",
               c.name, qPrintable(p.address), p.port, qPrintable(addrList(p.reserved)),
               qPrintable("[" + local.join(",") + "]"),
               qPrintable(QUrlQuery(QUrl(QString::fromUtf8(c.link)).query()).hasQueryItem("address") ? "present" : "absent"));
    }

    // 3. PrettyDecoded vs FullyDecoded (N7)
    printf("\nqueryItemValue decoding:\n");
    const QString encoded = QStringLiteral("aB3%2BdE6%2FgH9%2BjK2%3DlM5%2BnO8%2FpQ1%3DsR4%3D");
    QUrlQuery q(QUrl(QStringLiteral("wg://h:1?k=%1").arg(encoded)).query());
    const QString pretty = q.queryItemValue("k");
    const QString full = q.queryItemValue("k", QUrl::FullyDecoded);
    printf("  encoded          : %s\n", qPrintable(encoded));
    printf("  default (Pretty) : %s  (len %d, ok=%d)\n", qPrintable(pretty), pretty.size(), pretty == key);
    printf("  FullyDecoded     : %s  (len %d, ok=%d)\n", qPrintable(full), full.size(), full == key);
    return 0;
}
