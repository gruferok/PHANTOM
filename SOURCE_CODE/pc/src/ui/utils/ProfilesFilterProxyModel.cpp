#include "include/ui/utils/ProfilesFilterProxyModel.h"
#include "include/ui/utils/ProfilesTableModel.h"
#include "include/database/entities/ProfileTestMarker.h"
#include "include/testing/MarkerFilter.h"
#include <QRegularExpression>

namespace {
    const QString portPrefix = QStringLiteral("port=");

    QString normalizeMetricQuery(const QString &raw, const QString &metric,
                                 const QString &bareOp, const QString &stagePrefix = {}) {
        const QString trimmed = raw.trimmed();
        if (trimmed.isEmpty()) return {};
        const QStringList parts = trimmed.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
        QStringList out;
        out.reserve(parts.size());
        static const QRegularExpression numRe(QStringLiteral("^\\d+(?:\\.\\d+)?$"));
        static const QRegularExpression cmpRe(QStringLiteral("^(<=|>=|<|>|=)\\d+(?:\\.\\d+)?$"));
        for (const QString &tok : parts) {
            const QString lower = tok.toLower();
            if (numRe.match(tok).hasMatch()) {
                out.append(metric + bareOp + tok);
            } else if (cmpRe.match(tok).hasMatch()) {
                out.append(metric + tok);
            } else if (!stagePrefix.isEmpty() &&
                       (lower == QLatin1String("pass") || lower == QLatin1String("ok") || lower == QStringLiteral("✓"))) {
                out.append(stagePrefix + QStringLiteral(":pass"));
            } else if (!stagePrefix.isEmpty() &&
                       (lower == QLatin1String("fail") || lower == QStringLiteral("✗"))) {
                out.append(stagePrefix + QStringLiteral(":fail"));
            } else if (!stagePrefix.isEmpty() &&
                       (lower == QLatin1String("untested") || lower == QStringLiteral("—"))) {
                out.append(stagePrefix + QStringLiteral(":untested"));
            } else {
                out.append(tok);
            }
        }
        return out.join(QLatin1Char(' '));
    }

    QString normalizeStageQuery(const QString &raw, const QString &stagePrefix) {
        const QString trimmed = raw.trimmed();
        if (trimmed.isEmpty()) return {};
        const QStringList parts = trimmed.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
        QStringList out;
        out.reserve(parts.size());
        for (const QString &tok : parts) {
            const QString lower = tok.toLower();
            if (lower == QLatin1String("pass") || lower == QLatin1String("ok") || lower == QStringLiteral("✓")) {
                out.append(stagePrefix + QStringLiteral(":pass"));
            } else if (lower == QLatin1String("fail") || lower == QStringLiteral("✗")) {
                out.append(stagePrefix + QStringLiteral(":fail"));
            } else if (lower == QLatin1String("untested") || lower == QStringLiteral("—")) {
                out.append(stagePrefix + QStringLiteral(":untested"));
            } else {
                out.append(tok);
            }
        }
        return out.join(QLatin1Char(' '));
    }
}

ProfilesFilterProxyModel::ProfilesFilterProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent) {
    // Re-tests a row on dataChanged, so test results arriving mid-run move it in
    // and out of an active filter on their own.
    setDynamicSortFilter(true);
}

ProfilesTableModel *ProfilesFilterProxyModel::profilesModel() const {
    return qobject_cast<ProfilesTableModel *>(sourceModel());
}

bool ProfilesFilterProxyModel::hasActiveFilter() const {
    return !m_state.isEmpty();
}

void ProfilesFilterProxyModel::setFilters(const FilterState &state) {
    if (m_state == state) return;
    m_state = state;
    invalidateRowsFilter();
}

void ProfilesFilterProxyModel::setFilters(const QString &type, const QString &address,
                                          const QString &name, const QString &testQuery,
                                          const QString &sourceQuery, const QString &markersQuery) {
    FilterState next;
    next.type = type;
    next.address = address;
    next.name = name;
    next.testQuery = testQuery;
    next.sourceQuery = sourceQuery;
    next.markersQuery = markersQuery;
    setFilters(next);
}

int ProfilesFilterProxyModel::toSourceRow(int proxyRow) const {
    const QModelIndex idx = mapToSource(index(proxyRow, 0));
    return idx.isValid() ? idx.row() : -1;
}

int ProfilesFilterProxyModel::toProxyRow(int sourceRow) const {
    if (!sourceModel()) return -1;
    const QModelIndex idx = mapFromSource(sourceModel()->index(sourceRow, 0));
    return idx.isValid() ? idx.row() : -1;
}

bool ProfilesFilterProxyModel::portMatches(int port, const QString &raw) const {
    const QString val = raw.mid(portPrefix.size()).trimmed();
    if (!val.contains(':')) return val.isEmpty() ? false : port == val.toInt();
    const QStringList parts = val.split(':');
    const bool minOk = parts[0].isEmpty() || port >= parts[0].toInt();
    const bool maxOk = (parts.size() < 2 || parts[1].isEmpty()) || port <= parts[1].toInt();
    return minOk && maxOk;
}

bool ProfilesFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &) const {
    if (!hasActiveFilter()) return true;
    auto *model = profilesModel();
    if (!model) return true;
    // A profile that failed to load stays visible rather than becoming unreachable.
    const auto *key = model->filterKeyAt(sourceRow);
    if (!key) return true;

    if (!m_state.searchQuery.trimmed().isEmpty()) {
        const QString sq = m_state.searchQuery.trimmed();
        if (sq.startsWith(portPrefix, Qt::CaseInsensitive)) {
            if (!portMatches(key->port, sq)) return false;
        } else {
            const bool anyHit =
                key->name.contains(sq, Qt::CaseInsensitive) ||
                key->address.contains(sq, Qt::CaseInsensitive) ||
                key->type.contains(sq, Qt::CaseInsensitive) ||
                key->country.contains(sq, Qt::CaseInsensitive) ||
                key->source.contains(sq, Qt::CaseInsensitive) ||
                key->sourceDetail.contains(sq, Qt::CaseInsensitive) ||
                key->displayTestResult.contains(sq, Qt::CaseInsensitive);
            if (!anyHit) return false;
        }
    }

    if (!m_state.address.isEmpty()) {
        if (m_state.address.startsWith(portPrefix)) {
            if (!portMatches(key->port, m_state.address)) return false;
        } else if (!key->address.contains(m_state.address, Qt::CaseInsensitive)) {
            return false;
        }
    }
    if (!m_state.name.isEmpty() && !key->name.contains(m_state.name, Qt::CaseInsensitive)) return false;
    if (!m_state.type.isEmpty() && !key->type.contains(m_state.type, Qt::CaseInsensitive)) return false;
    if (!m_state.sourceQuery.isEmpty()) {
        if (!key->source.contains(m_state.sourceQuery, Qt::CaseInsensitive) &&
            !key->sourceDetail.contains(m_state.sourceQuery, Qt::CaseInsensitive)) {
            return false;
        }
    }
    if (!m_state.countryQuery.isEmpty()) {
        const QStringList tokens =
            m_state.countryQuery.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
        bool anyMatch = tokens.isEmpty();
        for (QString tok : tokens) {
            if (tok.startsWith(QStringLiteral("country:"), Qt::CaseInsensitive)) {
                tok = tok.mid(8);
            }
            if (tok == QLatin1String("-") || tok == QStringLiteral("—") ||
                tok.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) {
                if (key->country.trimmed().isEmpty()) {
                    anyMatch = true;
                    break;
                }
            } else if (!tok.isEmpty() && key->country.contains(tok, Qt::CaseInsensitive)) {
                anyMatch = true;
                break;
            }
        }
        if (!anyMatch) return false;
    }

    const bool needMarkerInput =
        !m_state.testQuery.isEmpty() || !m_state.markersQuery.isEmpty() ||
        !m_state.complianceQuery.isEmpty() || !m_state.pingQuery.isEmpty() ||
        !m_state.chainQuery.isEmpty() || !m_state.dlQuery.isEmpty() ||
        !m_state.ulQuery.isEmpty() || !m_state.servicesQuery.isEmpty();

    if (needMarkerInput) {
        Configs::MarkerFilterInput input;
        input.latencyMs = key->latency;
        input.dlBps = key->dlBps;
        input.ulBps = key->ulBps;
        input.country = key->country.toStdString();
        input.displayTestResult = key->displayTestResult.toStdString();
        input.markers = key->markers;

        if (!m_state.testQuery.isEmpty() && !Configs::MatchesMarkerFilter(input, m_state.testQuery.toStdString())) {
            return false;
        }
        if (!m_state.markersQuery.isEmpty() && !Configs::MatchesMarkerFilter(input, m_state.markersQuery.toStdString())) {
            return false;
        }
        if (!m_state.complianceQuery.isEmpty()) {
            const QString q = normalizeMetricQuery(m_state.complianceQuery, QStringLiteral("passed"), QStringLiteral(">="));
            if (!Configs::MatchesMarkerFilter(input, q.toStdString())) return false;
        }
        if (!m_state.pingQuery.isEmpty()) {
            const QString q = normalizeMetricQuery(m_state.pingQuery, QStringLiteral("ping"),
                                                   QStringLiteral("<="), QStringLiteral("direct_ping"));
            if (!Configs::MatchesMarkerFilter(input, q.toStdString())) return false;
        }
        if (!m_state.dlQuery.isEmpty()) {
            const QString q = normalizeMetricQuery(m_state.dlQuery, QStringLiteral("dl"),
                                                   QStringLiteral(">="), QStringLiteral("dl"));
            if (!Configs::MatchesMarkerFilter(input, q.toStdString())) return false;
        }
        if (!m_state.ulQuery.isEmpty()) {
            const QString q = normalizeMetricQuery(m_state.ulQuery, QStringLiteral("ul"),
                                                   QStringLiteral(">="), QStringLiteral("ul"));
            if (!Configs::MatchesMarkerFilter(input, q.toStdString())) return false;
        }
        if (!m_state.chainQuery.isEmpty()) {
            const QString q = normalizeStageQuery(m_state.chainQuery, QStringLiteral("chain"));
            if (!Configs::MatchesMarkerFilter(input, q.toStdString())) return false;
        }
        if (!m_state.servicesQuery.isEmpty()) {
            const QString q = normalizeStageQuery(m_state.servicesQuery, QStringLiteral("services"));
            if (!Configs::MatchesMarkerFilter(input, q.toStdString())) return false;
        }
    }
    return true;
}
