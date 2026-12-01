#include "include/database/entities/PoolSource.h"

#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

namespace Configs {
    QString SourceKindToString(SourceKind kind) {
        switch (kind) {
            case SourceKind::Raw: return QStringLiteral("raw");
            case SourceKind::UrlList: return QStringLiteral("url_list");
            case SourceKind::Repository: return QStringLiteral("repository");
            default: return QStringLiteral("subscription");
        }
    }

    SourceKind SourceKindFromString(const QString& raw) {
        // Anything unrecognised reads as a subscription: that is the kind whose
        // refresh is driven by the remote, so a corrupted row keeps updating
        // instead of freezing into a block nobody can refresh.
        if (raw == QStringLiteral("raw")) return SourceKind::Raw;
        if (raw == QStringLiteral("url_list")) return SourceKind::UrlList;
        if (raw == QStringLiteral("repository")) return SourceKind::Repository;
        return SourceKind::Subscription;
    }

    QStringList PoolSource::Urls() const {
        // A repository has no addresses until it is scanned, and scanning is a
        // network call this must not make. Reporting none is not the same as
        // reporting an empty repository: the caller that refreshes knows to ask
        // the scanner, and the caller that only displays has nothing to show yet.
        if (kind == SourceKind::Raw || kind == SourceKind::Repository) return {};
        if (kind == SourceKind::Subscription) {
            const auto single = payload.trimmed();
            return single.isEmpty() ? QStringList{} : QStringList{single};
        }

        // Repeats are dropped here rather than at fetch time so that the count
        // shown to the user is the count of addresses actually visited: forty
        // lines with two duplicates is thirty-eight fetches, and reporting
        // "38 of 40" would read as two failures.
        QStringList urls;
        QSet<QString> seen;
        for (const auto& line : payload.split('\n')) {
            const auto url = line.trimmed();
            // A leading # comments a line out, which is how a list of forty
            // gets one address disabled without losing it.
            if (url.isEmpty() || url.startsWith('#')) continue;
            if (seen.contains(url)) continue;
            seen.insert(url);
            urls.append(url);
        }
        return urls;
    }

    QString FormatSourceUrlLabel(const QString& rawUrl) {
        const QString url = rawUrl.trimmed();
        if (url.isEmpty()) return {};
        static const QRegularExpression rawRe(
            R"(^https?://raw\.githubusercontent\.com/([^/\s]+)/([^/\s]+)/[^/\s]+/(.+)$)",
            QRegularExpression::CaseInsensitiveOption);
        if (const auto m = rawRe.match(url); m.hasMatch()) {
            const QString filename = m.captured(3).section('/', -1);
            return filename.isEmpty() ? (m.captured(1) + '/' + m.captured(2))
                                      : (m.captured(1) + '/' + m.captured(2) + " (" + filename + ")");
        }
        static const QRegularExpression ghRe(
            R"(^(?:https?://)?(?:www\.)?github\.com/([^/\s]+)/([^/\s?#]+)(?:/(?:tree|blob)/[^/\s?#]+(?:/([^\s?#]*))?)?)",
            QRegularExpression::CaseInsensitiveOption);
        if (const auto match = ghRe.match(url); match.hasMatch()) {
            QString owner = match.captured(1);
            QString repo = match.captured(2);
            if (repo.endsWith(QLatin1String(".git"), Qt::CaseInsensitive)) repo.chop(4);
            QString subPath = match.captured(3);
            while (subPath.endsWith('/')) subPath.chop(1);
            if (!subPath.isEmpty()) {
                return owner + '/' + repo + '/' + subPath;
            }
            return owner + '/' + repo;
        }
        const QUrl parsed(url);
        if (parsed.isValid() && !parsed.host().isEmpty()) {
            QString path = parsed.path();
            if (path == QLatin1String("/")) path.clear();
            QString combined = parsed.host() + path;
            if (combined.size() > 64) combined = combined.left(61) + QStringLiteral("...");
            return combined;
        }
        return url.left(80);
    }

    QString FormatDefaultSourceName(const PoolSource& source) {
        if (source.kind == SourceKind::Repository) {
            const QString label = FormatSourceUrlLabel(source.payload);
            return label.isEmpty() ? QObject::tr("Unnamed repository") : label;
        }

        if (source.kind == SourceKind::Subscription) {
            const QString label = FormatSourceUrlLabel(source.payload);
            return label.isEmpty() ? QObject::tr("Unnamed subscription") : label;
        }

        if (source.kind == SourceKind::UrlList) {
            const auto urls = source.Urls();
            if (urls.isEmpty()) return QObject::tr("Unnamed URL list");
            if (urls.size() == 1) return FormatSourceUrlLabel(urls.first());
            return QObject::tr("%1 (+%2)").arg(FormatSourceUrlLabel(urls.first()).left(56)).arg(urls.size() - 1);
        }

        if (source.kind == SourceKind::Raw) {
            return QObject::tr("Pasted links");
        }

        const QString payload = source.payload.trimmed();
        return payload.isEmpty() ? QObject::tr("Unnamed source") : payload.left(80);
    }
} // namespace Configs
