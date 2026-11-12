#pragma once

#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <functional>

namespace Configs {
    class SubIdentity;
    struct IdentityDefaults;
    // Declared here rather than pulling in the entity header: this is a global
    // header, and it needs the shape of a name/value pair, not the definition of
    // an identity. Same type as the alias in SubIdentity.h, so the two coexist.
    using HeaderPair = QPair<QString, QString>;
}

namespace Configs_network {
    struct HTTPResponse {
        // Non-empty when Qt reported any failure, and that includes every
        // non-2xx status: to Qt an HTTP error is an error. `data` still holds
        // the body in that case.
        QString error;
        QByteArray data;
        QList<QPair<QByteArray, QByteArray>> header;
        // Status of the reply, 0 when nothing came back at all. This is what
        // separates "the server answered, unhappily" from "there was no
        // answer" - a distinction `error` cannot make, and one that probes
        // keying on the body need: a service check reads the body of a 4xx as
        // readily as that of a 200, because the refusal is often the answer it
        // is looking for.
        int status = 0;
    };

    struct DownloadProgressReport
    {
        QString fileName;
        qint64 downloadedSize;
        qint64 totalSize;
    };

    class NetworkRequestHelper : QObject {
        Q_OBJECT

        explicit NetworkRequestHelper(QObject *parent) : QObject(parent){};

        ~NetworkRequestHelper() override = default;
        ;

    public:
        // `identity` overrides the application-wide client persona for this one
        // request; null keeps the global behaviour. `sendHwid` still gates the
        // device headers of that global path, so callers that never wanted them
        // are unaffected.
        //
        // `extraHeaders` are set last, so a caller carrying its own credential
        // wins over the persona. Needed by the service-check editor's "test
        // now": a check whose headers are dropped answers as if it had no
        // credentials at all, and the preview then disagrees with every real
        // run - which is worse than having no preview.
        static HTTPResponse HttpGet(const QString &url, bool sendHwid = false, bool useProxy = false,
                                    const Configs::SubIdentity *identity = nullptr,
                                    const QList<Configs::HeaderPair> &extraHeaders = {});

        // The same request with the verb chosen by the caller. HttpGet is this
        // with "GET" and no body.
        //
        // Wanted by the service-check editor, whose checks may be POSTs: a
        // preview that always sent GET was testing a request the real run never
        // makes, and an endpoint answering the wrong verb differently would have
        // sent the reader off after the wrong problem.
        static HTTPResponse HttpSend(const QString &method, const QString &url, const QByteArray &body,
                                     bool sendHwid = false, bool useProxy = false,
                                     const Configs::SubIdentity *identity = nullptr,
                                     const QList<Configs::HeaderPair> &extraHeaders = {});

        static QString GetHeader(const QList<QPair<QByteArray, QByteArray>> &header, const QString &name);

        // The fallbacks an identity inherits from: this machine's real details,
        // overridden by the application-wide custom parameters. What every
        // subscription request resolves against, and what "Export to phone"
        // bakes into the bundle so the phone presents itself the same way.
        static Configs::IdentityDefaults IdentityDefaults(bool sendDeviceHeaders);

        static QString DownloadAsset(const QString &url, const QString &fileName);
    };
} // namespace Configs_network

using namespace Configs_network;
