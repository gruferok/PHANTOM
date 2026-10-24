#include "include/global/HTTPRequestHelper.hpp"

#include <QNetworkProxy>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QFile>
#include <QSaveFile>
#include <QApplication>
#include <QMap>
#include <QStringList>
#include <QUrlQuery>



#include "include/global/Configs.hpp"
#include "include/ui/mainwindow.h"
#include "include/global/DeviceDetailsHelper.hpp"
#include "include/database/entities/SubIdentity.h"

namespace Configs_network {

    // Parsing the custom parameters here rather than at the header keeps the
    // legacy global setting working exactly as before identities existed.
    Configs::IdentityDefaults NetworkRequestHelper::IdentityDefaults(bool sendDeviceHeaders) {
        const auto *settings = Configs::dataManager->settingsRepo.get();
        const auto details = GetDeviceDetails();

        Configs::IdentityDefaults defaults;
        defaults.userAgent = settings->GetUserAgent();
        defaults.hwid = details.hwid;
        defaults.os = details.os;
        defaults.osVersion = details.osVersion;
        defaults.model = details.model;
        defaults.sendDeviceHeaders = sendDeviceHeaders;

        if (settings->sub_custom_hwid_params.isEmpty()) return defaults;

        const QStringList pairs = settings->sub_custom_hwid_params.split(',');
        for (const QString &pair : pairs) {
            const QString trimmed = pair.trimmed();
            const int eqPos = trimmed.indexOf('=');
            if (eqPos <= 0) continue;
            const QString key = trimmed.left(eqPos).trimmed().toLower();
            const QString value = trimmed.mid(eqPos + 1).trimmed();
            if (value.isEmpty() || !Configs::SubIdentity::IsSafeHeaderValue(value)) continue;

            if (key == "hwid") defaults.hwid = value;
            else if (key == "os") defaults.os = value;
            else if (key == "osversion") defaults.osVersion = value;
            else if (key == "model") defaults.model = value;
        }
        return defaults;
    }

    namespace {
        // Identity-supplied query parameters are appended, never substituted for
        // what the subscription URL already carries: the token usually lives
        // there and dropping it would turn a working URL into a 404.
        QUrl withIdentityParams(const QString &url, const QList<Configs::HeaderPair> &params) {
            QUrl parsed(url);
            if (params.isEmpty()) return parsed;
            QUrlQuery query(parsed);
            for (const auto &[name, value] : params) query.addQueryItem(name, value);
            parsed.setQuery(query);
            return parsed;
        }
    } // namespace

    HTTPResponse NetworkRequestHelper::HttpGet(const QString &url, bool sendHwid, bool useProxy,
                                               const Configs::SubIdentity *identity,
                                               const QList<Configs::HeaderPair> &extraHeaders) {
        return HttpSend(QStringLiteral("GET"), url, {}, sendHwid, useProxy, identity, extraHeaders);
    }

    HTTPResponse NetworkRequestHelper::HttpSend(const QString &method, const QString &url,
                                                const QByteArray &body, bool sendHwid, bool useProxy,
                                                const Configs::SubIdentity *identity,
                                                const QList<Configs::HeaderPair> &extraHeaders) {
        QNetworkRequest request;
        QNetworkAccessManager accessManager;
        accessManager.setTransferTimeout(10000);

        const auto defaults = IdentityDefaults(sendHwid);
        const auto resolved = identity != nullptr ? identity->Resolve(defaults)
                                                  : Configs::SubIdentity::ResolveDefaults(defaults);
        request.setUrl(withIdentityParams(url, resolved.urlParams));
        if (Configs::dataManager->settingsRepo->net_use_proxy || Configs::dataManager->settingsRepo->spmode_system_proxy || useProxy) {
            if (Configs::dataManager->settingsRepo->started_id < 0) {
                return HTTPResponse{QObject::tr("Request with proxy but no profile started.")};
            }
            QNetworkProxy p;
            p.setType(QNetworkProxy::HttpProxy);
            p.setHostName(Configs::dataManager->settingsRepo->inbound_address == "::" ? "127.0.0.1" : Configs::dataManager->settingsRepo->inbound_address);
            p.setPort(Configs::dataManager->settingsRepo->inbound_socks_port);
            if (Configs::dataManager->settingsRepo->inbound_auth) {
                p.setUser(Configs::dataManager->settingsRepo->inbound_user);
                p.setPassword(Configs::dataManager->settingsRepo->inbound_pass);
            }
            accessManager.setProxy(p);
        }
        // Set attribute
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        if (!resolved.userAgent.isEmpty()) {
            request.setHeader(QNetworkRequest::KnownHeaders::UserAgentHeader, resolved.userAgent);
        }
        if (Configs::dataManager->settingsRepo->net_insecure) {
            QSslConfiguration c;
            c.setPeerVerifyMode(QSslSocket::PeerVerifyMode::VerifyNone);
            request.setSslConfiguration(c);
        }
        // Device and custom headers, already sanitised and resolved against the
        // global defaults by SubIdentity.
        for (const auto &[name, value] : resolved.headers) {
            request.setRawHeader(name, value);
        }
        // Set after the persona so a caller's own credential wins. Blank values
        // are skipped: a header left empty is one not filled in yet, and sending
        // it makes the request look malformed rather than unauthenticated.
        for (const auto &[name, value] : extraHeaders) {
            if (name.isEmpty() || value.isEmpty()) continue;
            // CR or LF here would split one request into two. Callers are
            // expected to have cleaned their own headers already; this is the
            // backstop, because what arrives is typed into free-text fields and
            // pasted out of browsers.
            if (!Configs::SubIdentity::IsSafeHeaderName(name)) continue;
            if (value.contains(QLatin1Char('\n')) || value.contains(QLatin1Char('\r'))) continue;
            request.setRawHeader(name.toUtf8(), value.toUtf8());
        }
        //
        // Anything beyond the three Qt names outright is sent as a custom verb, so
        // a check aimed at an endpoint wanting PUT or DELETE is not silently
        // turned into a GET.
        const QString verb = method.trimmed().isEmpty() ? QStringLiteral("GET") : method.trimmed().toUpper();
        QNetworkReply *_reply = nullptr;
        if (verb == QLatin1String("GET")) _reply = accessManager.get(request);
        else if (verb == QLatin1String("HEAD")) _reply = accessManager.head(request);
        else if (verb == QLatin1String("POST")) _reply = accessManager.post(request, body);
        else _reply = accessManager.sendCustomRequest(request, verb.toUtf8(), body);
        connect(_reply, &QNetworkReply::sslErrors, _reply, [](const QList<QSslError> &errors) {
            QStringList error_str;
            for (const auto &err: errors) {
                error_str << err.errorString();
            }
            MW_show_log(QString("SSL Errors: %1 %2").arg(error_str.join(","), Configs::dataManager->settingsRepo->net_insecure ? "(Ignored)" : ""));
        });
        // Wait for response
        QEventLoop loop;
        connect(_reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();

        //
        // Recorded separately from `error` rather than folded into it: callers
        // that only ever wanted "did this work" keep the behaviour they had,
        // and the ones that need the body of a 4xx can now tell that a reply
        // arrived at all.
        const int status = _reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto result = HTTPResponse{_reply->error() == QNetworkReply::NetworkError::NoError ? "" : _reply->errorString(),
                                       _reply->readAll(), _reply->rawHeaderPairs(), status};
        _reply->deleteLater();
        return result;
    }

    QString NetworkRequestHelper::GetHeader(const QList<QPair<QByteArray, QByteArray>> &header, const QString &name) {
        for (const auto &p: header) {
            if (QString(p.first).toLower() == name.toLower()) return p.second;
        }
        return "";
    }

    QString NetworkRequestHelper::DownloadAsset(const QString &url, const QString &fileName) {
        QNetworkRequest request;
        QNetworkAccessManager accessManager;
        accessManager.setTransferTimeout(60000);
        request.setUrl(url);

        const auto filePath = Configs::GetBasePath() + "/" + fileName;
        QSaveFile output(filePath);
        // Never fall back to truncating the installed asset in place. commit() below performs
        // the replacement only after a complete response has reached the temporary file.
        output.setDirectWriteFallback(false);
        if (!output.open(QIODevice::WriteOnly)) return QObject::tr("Could not open file.");

        if (Configs::dataManager->settingsRepo->net_use_proxy || Configs::dataManager->settingsRepo->spmode_system_proxy) {
            if (Configs::dataManager->settingsRepo->started_id < 0) {
                return QObject::tr("Request with proxy but no profile started.");
            }
            QNetworkProxy p;
            p.setType(QNetworkProxy::HttpProxy);
            p.setHostName(Configs::dataManager->settingsRepo->inbound_address == "::" ? "127.0.0.1" : Configs::dataManager->settingsRepo->inbound_address);
            p.setPort(Configs::dataManager->settingsRepo->inbound_socks_port);
            if (Configs::dataManager->settingsRepo->inbound_auth) {
                p.setUser(Configs::dataManager->settingsRepo->inbound_user);
                p.setPassword(Configs::dataManager->settingsRepo->inbound_pass);
            }
            accessManager.setProxy(p);
        }
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        if (Configs::dataManager->settingsRepo->net_insecure) {
            QSslConfiguration c;
            c.setPeerVerifyMode(QSslSocket::PeerVerifyMode::VerifyNone);
            request.setSslConfiguration(c);
        }

        auto _reply = accessManager.get(request);
        connect(_reply, &QNetworkReply::sslErrors, _reply, [](const QList<QSslError> &errors) {
            QStringList error_str;
            for (const auto &err: errors) {
                error_str << err.errorString();
            }
            MW_show_log(QString("SSL Errors: %1 %2").arg(error_str.join(","), Configs::dataManager->settingsRepo->net_insecure ? "(Ignored)" : ""));
        });
        connect(_reply, &QNetworkReply::downloadProgress, _reply, [&](qint64 bytesReceived, qint64 bytesTotal)
        {
            runOnUiThread([=]{
                GetMainWindow()->setDownloadReport(DownloadProgressReport{fileName, bytesReceived, bytesTotal}, true);
                GetMainWindow()->UpdateDataView();
            });
        });

        constexpr qint64 maxAssetBytes = 512LL * 1024 * 1024;
        qint64 bytesWritten = 0;
        QString writeError;
        auto drainReply = [&] {
            if (!writeError.isEmpty()) return;
            while (_reply->bytesAvailable() > 0) {
                const QByteArray chunk = _reply->read(1024 * 1024);
                if (chunk.isEmpty()) break;
                bytesWritten += chunk.size();
                if (bytesWritten > maxAssetBytes) {
                    writeError = QObject::tr("Download failed: response exceeds %1 bytes.").arg(maxAssetBytes);
                    _reply->abort();
                    return;
                }
                if (output.write(chunk) != chunk.size()) {
                    writeError = QObject::tr("Could not write file.");
                    _reply->abort();
                    return;
                }
            }
        };

        QEventLoop loop;
        connect(_reply, &QNetworkReply::readyRead, &loop, drainReply);
        connect(_reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        drainReply(); // finished may be the last signal; do not leave its final bytes buffered
        runOnUiThread([=]
        {
            GetMainWindow()->setDownloadReport({}, false);
            GetMainWindow()->UpdateDataView(true);
        });
        const auto netErr = _reply->error();
        const QString netErrStr = _reply->errorString();
        const int httpStatus = _reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        _reply->deleteLater();

        if (!writeError.isEmpty()) {
            output.cancelWriting();
            return writeError;
        }
        if (netErr != QNetworkReply::NetworkError::NoError) {
            output.cancelWriting();
            return netErrStr;
        }
        if (httpStatus != 0 && (httpStatus < 200 || httpStatus >= 300)) {
            output.cancelWriting();
            return QObject::tr("Download failed: server returned HTTP status %1.").arg(httpStatus);
        }
        if (bytesWritten == 0) {
            output.cancelWriting();
            return QObject::tr("Download failed: the server returned an empty response.");
        }
        if (!output.commit()) return QObject::tr("Could not save downloaded file.");
        return "";
    }

} // namespace Configs_network
