#include "include/configs/pool/RepoScanner.h"

#include "include/global/HTTPRequestHelper.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>

namespace Configs {
    namespace {
        // A subscription file is text, and text listing servers is small. Two
        // megabytes is already far past anything real; past it the file is a
        // database dump or a binary that happened to dodge the name filter.
        constexpr int kMaxFileBytes = 2 * 1024 * 1024;

        // Downloading is the slow part - one request per file, in sequence - so
        // the scan is bounded. Measured against mahdibland/V2RayAggregator, a
        // typical aggregator: 1592 files in the tree, 1563 of them plausible,
        // because the useful ones are .txt, .yml and extensionless, which is
        // also what everything else in such a repository looks like. No name
        // filter separates those, so the count has to be capped instead.
        constexpr int kMaxFiles = 120;

        struct RepoRef {
            QString owner;
            QString repo;
            QString ref;     // empty means "whatever the default branch is"
            QString subPath; // empty means the whole repository
            bool valid = false;
        };

        // github.com/<owner>/<repo>[.git][/tree|blob/<ref>[/<sub/path>]]
        RepoRef parseGithub(const QString& url) {
            static const QRegularExpression head(
                R"(^(?:https?://)?(?:www\.)?github\.com/([^/\s]+)/([^/\s?#]+))",
                QRegularExpression::CaseInsensitiveOption);

            RepoRef out;
            const auto match = head.match(url.trimmed());
            if (!match.hasMatch()) return out;

            out.owner = match.captured(1);
            out.repo = match.captured(2);
            if (out.repo.endsWith(".git", Qt::CaseInsensitive)) out.repo.chop(4);
            if (out.owner.isEmpty() || out.repo.isEmpty()) return out;
            out.valid = true;

            // The rest of the path, if any, names a branch and possibly a folder.
            const QString rest = url.trimmed().mid(match.capturedEnd(0));
            static const QRegularExpression tail(
                R"(^/(?:tree|blob)/([^/\s?#]+)(?:/([^\s?#]*))?)",
                QRegularExpression::CaseInsensitiveOption);
            if (const auto tailMatch = tail.match(rest); tailMatch.hasMatch()) {
                // A branch name may itself contain slashes, and nothing in the
                // URL says where the branch stops and the folder starts. The
                // first segment is taken as the branch, which is right for
                // every ordinary name; a branch like "feature/x" has to be
                // reached by pointing at the repository and letting the default
                // branch answer, or by naming the folder alone.
                out.ref = tailMatch.captured(1);
                out.subPath = tailMatch.captured(2);
                while (out.subPath.endsWith('/')) out.subPath.chop(1);
            }
            return out;
        }

        // Extensions that never carry servers. See the note in the header for
        // why this is a denylist.
        bool deniedByName(const QString& path) {
            static const QSet<QString> denied = {
                // prose and markup
                "md", "markdown", "rst", "txt.bak", "html", "htm", "xml", "xsl",
                // code and build files
                "css", "scss", "js", "mjs", "ts", "tsx", "jsx", "py", "sh", "bash",
                "bat", "cmd", "ps1", "go", "rs", "java", "kt", "rb", "php", "pl",
                "c", "cc", "cpp", "h", "hpp", "cs", "swift", "lua", "sql", "sum",
                "mod", "lock", "gradle", "cmake", "make", "dockerfile", "env",
                // images, fonts, media, archives, binaries
                "png", "jpg", "jpeg", "gif", "svg", "ico", "webp", "bmp", "tiff",
                "mp3", "mp4", "webm", "mov", "avi", "pdf", "psd",
                "zip", "gz", "tgz", "bz2", "xz", "7z", "rar", "tar",
                "exe", "dll", "so", "dylib", "bin", "apk", "deb", "rpm", "msi",
                "ttf", "otf", "woff", "woff2", "eot",
                // repository furniture
                "gitignore", "gitattributes", "gitmodules", "editorconfig",
                "iml", "sln", "csproj", "srs", "db", "sqlite", "log",
            };

            const QString lower = path.toLower();

            // Paths that are never content, whatever the file is called.
            for (const auto& prefix : {".github/", ".git/", ".vscode/", ".idea/"}) {
                if (lower.startsWith(QLatin1String(prefix))) return true;
            }
            for (const auto& fragment : {"/.github/", "/node_modules/", "/vendor/", "/.git/"}) {
                if (lower.contains(QLatin1String(fragment))) return true;
            }

            const QString file = lower.mid(lower.lastIndexOf('/') + 1);
            for (const auto& name : {"license", "licence", "readme", "changelog",
                                     "contributing", "code_of_conduct", "makefile"}) {
                if (file == QLatin1String(name) || file.startsWith(QString(QLatin1String(name)) + '.')) {
                    return true;
                }
            }

            // A leading dot names the file, it does not introduce an extension:
            // ".gitignore" is the gitignore, not a nameless file of type
            // "gitignore". Dropping it before looking for the extension is what
            // makes those match the denylist at all.
            const QString bare = file.startsWith('.') ? file.mid(1) : file;
            const int dot = bare.lastIndexOf('.');
            if (dot < 0) return denied.contains(bare); // ".gitignore", or a plain name
            if (dot == 0) return false;
            return denied.contains(bare.mid(dot + 1));
        }

        // GitHub explains itself in the body, and the explanations differ in
        // ways that matter: a 403 is a rate limit on one day and "this
        // repository is blocked" on another, and telling a user to wait an hour
        // for a repository that will never come back is worse than saying
        // nothing. Observed live: mahdibland/V2RayAggregator answers 200,
        // barry-far/V2ray-Configs answers 403 with reason "tos".
        QString describeHttpFailure(const HTTPResponse& response, const RepoRef& ref) {
            QString said;
            if (const auto doc = QJsonDocument::fromJson(response.data); doc.isObject()) {
                said = doc.object().value("message").toString();
            }

            switch (response.status) {
                case 404:
                    return QObject::tr("repository %1/%2 was not found, or its branch does not exist")
                        .arg(ref.owner, ref.repo);
                case 401:
                case 403:
                case 429: {
                    if (!said.isEmpty() && !said.startsWith("API rate limit", Qt::CaseInsensitive)) {
                        return QObject::tr("GitHub refused the request: %1").arg(said);
                    }
                    // One tree request per scan against a limit of sixty an hour
                    // is not what exhausts it; a shared exit address is. Saying
                    // so beats "forbidden", which reads as a broken link.
                    return QObject::tr(
                        "GitHub refused the request (HTTP %1). Its unauthenticated limit is per IP "
                        "address, so an exit node shared with other users can use it up. Try again "
                        "later or from another server.")
                        .arg(response.status);
                }
                default:
                    if (!said.isEmpty()) {
                        return QObject::tr("GitHub answered HTTP %1: %2").arg(response.status).arg(said);
                    }
                    if (!response.error.isEmpty()) return response.error;
                    return QObject::tr("GitHub answered HTTP %1").arg(response.status);
            }
        }
    } // namespace

    bool RepoScanner::Handles(const QString& url) { return parseGithub(url).valid; }

    RepoScan RepoScanner::Discover(const QString& url, const std::function<void(const QString&)>& log) {
        RepoScan scan;

        const RepoRef ref = parseGithub(url);
        if (!ref.valid) {
            scan.error = QObject::tr("not a repository link this can scan: %1").arg(url);
            return scan;
        }

        // One request returns the whole file list. HEAD resolves to the default
        // branch, which saves asking what that branch is called.
        const QString branch = ref.ref.isEmpty() ? QStringLiteral("HEAD") : ref.ref;
        const QString api = QStringLiteral("https://api.github.com/repos/%1/%2/git/trees/%3?recursive=1")
                                .arg(QString::fromUtf8(QUrl::toPercentEncoding(ref.owner)),
                                     QString::fromUtf8(QUrl::toPercentEncoding(ref.repo)),
                                     QString::fromUtf8(QUrl::toPercentEncoding(branch)));

        if (log) log(QObject::tr("Scanning %1/%2 (%3)...").arg(ref.owner, ref.repo, branch));

        const auto response = NetworkRequestHelper::HttpGet(api);
        if (response.status != 200) {
            scan.error = describeHttpFailure(response, ref);
            return scan;
        }

        const auto doc = QJsonDocument::fromJson(response.data);
        if (!doc.isObject()) {
            scan.error = QObject::tr("GitHub returned something that is not a file tree");
            return scan;
        }

        const auto root = doc.object();
        if (root.value("truncated").toBool()) {
            scan.warning = QObject::tr(
                "the repository is too large for GitHub to return whole, so this is a partial list");
        }

        const QString prefix = ref.subPath.isEmpty() ? QString() : ref.subPath + '/';

        QStringList candidates;
        for (const auto entry : root.value("tree").toArray()) {
            const auto blob = entry.toObject();
            if (blob.value("type").toString() != QStringLiteral("blob")) continue;
            ++scan.blobs;

            const QString path = blob.value("path").toString();
            if (path.isEmpty()) continue;
            if (!prefix.isEmpty() && !path.startsWith(prefix)) continue;

            const int size = blob.value("size").toInt();
            if (size <= 0 || size > kMaxFileBytes || deniedByName(path)) {
                ++scan.skipped;
                continue;
            }
            candidates << path;
        }

        // When there are more candidates than can be fetched, the ones nearest
        // the top of the project win. That is where a project puts the combined
        // list it wants people to use; the deep folders are usually that same
        // list split by source or by protocol, which the pool would collapse
        // back into one set anyway.
        const int plausible = static_cast<int>(candidates.size());
        const bool capped = plausible > kMaxFiles;
        if (capped) {
            std::stable_sort(candidates.begin(), candidates.end(),
                             [](const QString& a, const QString& b) {
                                 return a.count('/') < b.count('/');
                             });
            candidates = candidates.mid(0, kMaxFiles);
        }

        for (const auto& path : candidates) {
            // Built by hand rather than percent-encoding the whole path: the
            // slashes are structure and must survive.
            QStringList encoded;
            for (const auto& segment : path.split('/')) {
                encoded << QString::fromUtf8(QUrl::toPercentEncoding(segment));
            }
            scan.urls << QStringLiteral("https://raw.githubusercontent.com/%1/%2/%3/%4")
                             .arg(QString::fromUtf8(QUrl::toPercentEncoding(ref.owner)),
                                  QString::fromUtf8(QUrl::toPercentEncoding(ref.repo)),
                                  QString::fromUtf8(QUrl::toPercentEncoding(branch)),
                                  encoded.join('/'));
        }

        if (capped) {
            const QString note =
                QObject::tr("%1 files looked plausible and the nearest %2 to the top were taken; "
                            "point the link at a folder to reach the rest")
                    .arg(plausible)
                    .arg(kMaxFiles);
            scan.warning = scan.warning.isEmpty() ? note : scan.warning + "; " + note;
        }

        if (scan.urls.isEmpty() && scan.error.isEmpty()) {
            scan.error = ref.subPath.isEmpty()
                             ? QObject::tr("no candidate files were found in %1/%2").arg(ref.owner, ref.repo)
                             : QObject::tr("no candidate files were found under %1").arg(ref.subPath);
        }

        if (log) {
            log(QObject::tr("Found %1 candidate files out of %2 in the tree.")
                    .arg(scan.urls.size())
                    .arg(scan.blobs));
        }
        return scan;
    }
} // namespace Configs
