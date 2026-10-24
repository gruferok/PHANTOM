#include "include/configs/pool/SourceUrl.h"

#include <QRegularExpression>

namespace Configs {
    namespace {
        constexpr auto kCaseless = QRegularExpression::CaseInsensitiveOption;

        // github.com/<owner>/<repo>/blob|raw/[refs/heads/]<ref>/<path>
        //
        // "blob" is the page a person copies out of the address bar and returns
        // markup; "raw" already redirects to the raw host, and rewriting it here
        // saves the redirect and lets Mirror() recognise the result. Group 3
        // captures which of the two it was, so the caller can tell a repair from
        // a shortcut.
        const QRegularExpression& githubPage() {
            static const QRegularExpression re(
                R"(^https?://(?:www\.)?github\.com/([^/\s]+)/([^/\s]+)/(blob|raw)/(?:refs/heads/)?([^/\s]+)/(.+)$)",
                kCaseless);
            return re;
        }

        // gitverse.ru/<owner>/<repo>/content/<branch>/<path>
        const QRegularExpression& gitversePage() {
            static const QRegularExpression re(
                R"(^https?://(?:www\.)?gitverse\.ru/([^/\s]+)/([^/\s]+)/content/([^/\s]+)/(.+)$)",
                kCaseless);
            return re;
        }

        // Anything past the path is not part of a file and would only produce a
        // miss on the address we build.
        QString barePath(const QString& path) {
            return path.section('?', 0, 0).section('#', 0, 0);
        }
    } // namespace

    QString SourceUrl::RawFile(const QString& url, bool* wasPage) {
        const QString trimmed = url.trimmed();
        if (wasPage != nullptr) *wasPage = false;

        if (const auto match = githubPage().match(trimmed); match.hasMatch()) {
            const QString path = barePath(match.captured(5));
            if (path.isEmpty()) return {};
            if (wasPage != nullptr) {
                *wasPage = match.captured(3).compare("blob", Qt::CaseInsensitive) == 0;
            }
            return QStringLiteral("https://raw.githubusercontent.com/%1/%2/%3/%4")
                .arg(match.captured(1), match.captured(2), match.captured(4), path);
        }

        if (const auto match = gitversePage().match(trimmed); match.hasMatch()) {
            const QString path = barePath(match.captured(4));
            if (path.isEmpty()) return {};
            if (wasPage != nullptr) *wasPage = true;
            return QStringLiteral("https://gitverse.ru/api/repos/%1/%2/raw/branch/%3/%4")
                .arg(match.captured(1), match.captured(2), match.captured(3), path);
        }

        return {};
    }

    QString SourceUrl::Mirror(const QString& url) {
        // Both shapes of the raw host: the short one this and the scanner emit,
        // and the "refs/heads" one the web UI's Raw button copies.
        static const QRegularExpression raw(
            R"(^https?://raw\.githubusercontent\.com/([^/\s]+)/([^/\s]+)/(?:refs/heads/)?([^/\s]+)/(.+)$)",
            kCaseless);

        const auto match = raw.match(url.trimmed());
        if (!match.hasMatch()) return {};

        const QString path = barePath(match.captured(4));
        if (path.isEmpty()) return {};

        return QStringLiteral("https://cdn.jsdelivr.net/gh/%1/%2@%3/%4")
            .arg(match.captured(1), match.captured(2), match.captured(3), path);
    }
} // namespace Configs
