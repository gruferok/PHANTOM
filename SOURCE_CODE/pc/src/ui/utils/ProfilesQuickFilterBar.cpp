#include "include/ui/utils/ProfilesQuickFilterBar.h"

#include <QComboBox>
#include <QDoubleValidator>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
    QString extractStageAndRemainder(const QString &raw,
                                     const QStringList &stagePrefixes,
                                     ProfilesQuickFilterBar::StageFilter &outStage) {
        outStage = ProfilesQuickFilterBar::StageFilter::Any;
        const QString trimmed = raw.trimmed();
        if (trimmed.isEmpty()) return {};
        const QStringList tokens =
            trimmed.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
        QStringList remainder;
        for (const QString &tok : tokens) {
            const QString lower = tok.toLower();
            bool matchedStage = false;
            if (lower == QLatin1String("pass") || lower == QLatin1String("ok") || lower == QStringLiteral("✓")) {
                outStage = ProfilesQuickFilterBar::StageFilter::Passed;
                matchedStage = true;
            } else if (lower == QLatin1String("fail") || lower == QStringLiteral("✗")) {
                outStage = ProfilesQuickFilterBar::StageFilter::Failed;
                matchedStage = true;
            } else if (lower == QLatin1String("untested") || lower == QStringLiteral("—")) {
                outStage = ProfilesQuickFilterBar::StageFilter::Untested;
                matchedStage = true;
            } else {
                for (const QString &pfx : stagePrefixes) {
                    const QString p = pfx.toLower() + QLatin1Char(':');
                    if (lower.startsWith(p)) {
                        const QString val = lower.mid(p.size());
                        if (val == QLatin1String("pass") || val == QLatin1String("ok")) {
                            outStage = ProfilesQuickFilterBar::StageFilter::Passed;
                            matchedStage = true;
                        } else if (val == QLatin1String("fail")) {
                            outStage = ProfilesQuickFilterBar::StageFilter::Failed;
                            matchedStage = true;
                        } else if (val == QLatin1String("untested") || val == QLatin1String("none")) {
                            outStage = ProfilesQuickFilterBar::StageFilter::Untested;
                            matchedStage = true;
                        }
                        break;
                    }
                }
            }
            if (!matchedStage) {
                QString clean = tok;
                for (const QString &pfx : {QStringLiteral("ping"), QStringLiteral("latency"),
                                           QStringLiteral("dl"), QStringLiteral("speed"), QStringLiteral("ul")}) {
                    if (clean.startsWith(pfx + QLatin1String("<="), Qt::CaseInsensitive) ||
                        clean.startsWith(pfx + QLatin1String(">="), Qt::CaseInsensitive)) {
                        clean = clean.mid(pfx.size() + 2);
                        break;
                    }
                    if (clean.startsWith(pfx + QLatin1Char('<'), Qt::CaseInsensitive) ||
                        clean.startsWith(pfx + QLatin1Char('>'), Qt::CaseInsensitive) ||
                        clean.startsWith(pfx + QLatin1Char('='), Qt::CaseInsensitive)) {
                        clean = clean.mid(pfx.size());
                        break;
                    }
                }
                if (clean.startsWith(QStringLiteral("<=")) || clean.startsWith(QStringLiteral(">="))) {
                    clean = clean.mid(2);
                }
                remainder.append(clean);
            }
        }
        return remainder.join(QLatin1Char(' '));
    }

    QString composeStageAndThreshold(ProfilesQuickFilterBar::StageFilter stage,
                                     const QString &thresholdRaw,
                                     const QString &defaultOp) {
        QStringList parts;
        const QString st = (stage == ProfilesQuickFilterBar::StageFilter::Passed)
                               ? QStringLiteral("pass")
                               : (stage == ProfilesQuickFilterBar::StageFilter::Failed)
                                     ? QStringLiteral("fail")
                                     : (stage == ProfilesQuickFilterBar::StageFilter::Untested)
                                           ? QStringLiteral("untested")
                                           : QString();
        if (!st.isEmpty()) parts.append(st);
        const QString num = thresholdRaw.trimmed();
        if (!num.isEmpty()) {
            if (num.startsWith('<') || num.startsWith('>') || num.startsWith('=')) {
                parts.append(num);
            } else {
                parts.append(defaultOp + num);
            }
        }
        return parts.join(QLatin1Char(' '));
    }
}

ProfilesQuickFilterBar::ProfilesQuickFilterBar(QWidget *parent)
    : QWidget(parent) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    // Row 1: Explicit Test/Metric Sorting + Stage Multi-Toggles + Filters toggle + Reset + Count
    auto *row1 = new QHBoxLayout();
    row1->setContentsMargins(0, 0, 0, 0);
    row1->setSpacing(6);

    auto *sortLbl = new QLabel(tr("Sort:"), this);
    row1->addWidget(sortLbl);

    m_sortCombo = new QComboBox(this);
    m_sortCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_sortCombo->addItem(tr("Compliance (best first)"), static_cast<int>(SortPreset::Compliance));
    m_sortCombo->addItem(tr("Ping / Latency"), static_cast<int>(SortPreset::Latency));
    m_sortCombo->addItem(tr("Download Speed (DL)"), static_cast<int>(SortPreset::DownloadSpeed));
    m_sortCombo->addItem(tr("Upload Speed (UL)"), static_cast<int>(SortPreset::UploadSpeed));
    m_sortCombo->addItem(tr("Direct Ping (passed first)"), static_cast<int>(SortPreset::DirectPing));
    m_sortCombo->addItem(tr("Chain Ping (passed first)"), static_cast<int>(SortPreset::ChainPing));
    m_sortCombo->addItem(tr("Services Check (passed first)"), static_cast<int>(SortPreset::Services));
    m_sortCombo->addItem(tr("Country (A → Z)"), static_cast<int>(SortPreset::Country));
    m_sortCombo->addItem(tr("Source / Subscription"), static_cast<int>(SortPreset::Source));
    m_sortCombo->addItem(tr("Name"), static_cast<int>(SortPreset::Name));
    m_sortCombo->addItem(tr("Address"), static_cast<int>(SortPreset::Address));
    m_sortCombo->addItem(tr("Type"), static_cast<int>(SortPreset::Type));
    m_sortCombo->setToolTip(tr("Sort profiles by test results, speed, ping, country or source"));
    row1->addWidget(m_sortCombo);

    m_sortDirBtn = new QToolButton(this);
    m_sortDirBtn->setAutoRaise(false);
    updateSortDirButton();
    row1->addWidget(m_sortDirBtn);

    auto makeStageBtn = [&](const QString &baseLabel, const QString &tip) {
        auto *btn = new QPushButton(this);
        btn->setFlat(false);
        btn->setCheckable(true);
        btn->setToolTip(tip);
        updateStageButton(btn, baseLabel, StageFilter::Any);
        row1->addWidget(btn);
        return btn;
    };

    m_pingBtn = makeStageBtn(tr("Ping"), tr("Click to cycle Direct Ping filter: Any → ✓ Passed → ✗ Failed → — Untested"));
    m_chainBtn = makeStageBtn(tr("Chain"), tr("Click to cycle Chain recovery filter: Any → ✓ Passed → ✗ Failed → — Untested"));
    m_speedBtn = makeStageBtn(tr("Speed"), tr("Click to cycle Speed test filter: Any → ✓ Passed → ✗ Failed → — Untested"));
    m_servicesBtn = makeStageBtn(tr("Services"), tr("Click to cycle Service check filter: Any → ✓ Passed → ✗ Failed → — Untested"));

    row1->addStretch(1);

    m_countLabel = new QLabel(this);
    m_countLabel->setText(tr("Shown: 0 / 0"));
    row1->addWidget(m_countLabel);

    m_moreFiltersBtn = new QPushButton(tr("Filters ▾"), this);
    m_moreFiltersBtn->setCheckable(true);
    m_moreFiltersBtn->setToolTip(tr("Show / hide extra filters (country, source, ping <= ms, DL/UL >= Mbps) and column filter boxes"));
    row1->addWidget(m_moreFiltersBtn);

    m_resetBtn = new QPushButton(tr("Reset"), this);
    m_resetBtn->setEnabled(false);
    m_resetBtn->setToolTip(tr("Clear all active filters"));
    row1->addWidget(m_resetBtn);

    root->addLayout(row1);

    // Row 2: Search + Status + Country + Source + Thresholds (toggled via Filters ▾ / Ctrl+F)
    m_row2Widget = new QWidget(this);
    auto *row2 = new QHBoxLayout(m_row2Widget);
    row2->setContentsMargins(0, 2, 0, 0);
    row2->setSpacing(6);

    m_searchEdit = new QLineEdit(m_row2Widget);
    m_searchEdit->setPlaceholderText(tr("Search: name, host, port=443..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setMinimumWidth(160);
    row2->addWidget(m_searchEdit, 2);

    m_statusCombo = new QComboBox(m_row2Widget);
    m_statusCombo->addItem(tr("Status: Any"), QString());
    m_statusCombo->addItem(tr("All passed (allpass)"), QStringLiteral("allpass"));
    m_statusCombo->addItem(tr("Passed (pass)"), QStringLiteral("pass"));
    m_statusCombo->addItem(tr("Tested only"), QStringLiteral("tested"));
    m_statusCombo->addItem(tr("Failed (fail)"), QStringLiteral("fail"));
    m_statusCombo->addItem(tr("Untested"), QStringLiteral("untested"));
    m_statusCombo->setToolTip(tr("Filter by overall test compliance status"));
    row2->addWidget(m_statusCombo);

    m_countryCombo = new QComboBox(m_row2Widget);
    m_countryCombo->addItem(tr("All countries"), QString());
    m_countryCombo->setToolTip(tr("Filter by server country"));
    row2->addWidget(m_countryCombo);

    m_sourceCombo = new QComboBox(m_row2Widget);
    m_sourceCombo->addItem(tr("All sources"), QString());
    m_sourceCombo->setMinimumWidth(140);
    m_sourceCombo->setToolTip(tr("Filter by subscription or GitHub repository source"));
    row2->addWidget(m_sourceCombo, 1);

    m_maxPingEdit = new QLineEdit(m_row2Widget);
    m_maxPingEdit->setPlaceholderText(tr("Ping <= ms"));
    m_maxPingEdit->setClearButtonEnabled(true);
    m_maxPingEdit->setMaximumWidth(95);
    m_maxPingEdit->setToolTip(tr("Maximum direct ping latency in ms (e.g. 200)"));
    row2->addWidget(m_maxPingEdit);

    m_minDlEdit = new QLineEdit(m_row2Widget);
    m_minDlEdit->setPlaceholderText(tr("DL >= Mbps"));
    m_minDlEdit->setClearButtonEnabled(true);
    m_minDlEdit->setMaximumWidth(95);
    m_minDlEdit->setToolTip(tr("Minimum download speed in Mbps (e.g. 10)"));
    row2->addWidget(m_minDlEdit);

    m_minUlEdit = new QLineEdit(m_row2Widget);
    m_minUlEdit->setPlaceholderText(tr("UL >= Mbps"));
    m_minUlEdit->setClearButtonEnabled(true);
    m_minUlEdit->setMaximumWidth(95);
    m_minUlEdit->setToolTip(tr("Minimum upload speed in Mbps (e.g. 2)"));
    row2->addWidget(m_minUlEdit);

    m_row2Widget->setVisible(false);
    root->addWidget(m_row2Widget);

    // Connections
    connect(m_sortCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const int presetVal = m_sortCombo->itemData(idx).toInt();
        const auto preset = static_cast<SortPreset>(presetVal);
        // Speeds default descending (fastest first); others default ascending/best-first
        m_sortDescending = (preset == SortPreset::DownloadSpeed || preset == SortPreset::UploadSpeed);
        updateSortDirButton();
        emit sortTriggered(presetVal, m_sortDescending);
    });
    connect(m_sortDirBtn, &QToolButton::clicked, this, [this] {
        m_sortDescending = !m_sortDescending;
        updateSortDirButton();
        const int presetVal = m_sortCombo->currentData().toInt();
        emit sortTriggered(presetVal, m_sortDescending);
    });

    auto connectStageBtn = [&](QPushButton *btn, const QString &label, StageFilter &target) {
        connect(btn, &QPushButton::clicked, this, [this, btn, label, &target] {
            target = nextStage(target);
            updateStageButton(btn, label, target);
            emitFilterChanged();
        });
    };
    connectStageBtn(m_pingBtn, tr("Ping"), m_pingStage);
    connectStageBtn(m_chainBtn, tr("Chain"), m_chainStage);
    connectStageBtn(m_speedBtn, tr("Speed"), m_speedStage);
    connectStageBtn(m_servicesBtn, tr("Services"), m_servicesStage);

    connect(m_moreFiltersBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_expanded = checked;
        m_row2Widget->setVisible(checked);
        emit expandedToggled(checked);
    });
    connect(m_resetBtn, &QPushButton::clicked, this, [this] {
        setFilterState(ProfilesFilterProxyModel::FilterState{});
        emit resetRequested();
        emit filterStateChanged(ProfilesFilterProxyModel::FilterState{});
    });

    connect(m_searchEdit, &QLineEdit::textChanged, this, [this] { emitFilterChanged(); });
    connect(m_maxPingEdit, &QLineEdit::textChanged, this, [this] { emitFilterChanged(); });
    connect(m_minDlEdit, &QLineEdit::textChanged, this, [this] { emitFilterChanged(); });
    connect(m_minUlEdit, &QLineEdit::textChanged, this, [this] { emitFilterChanged(); });
    connect(m_statusCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { emitFilterChanged(); });
    connect(m_countryCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { emitFilterChanged(); });
    connect(m_sourceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { emitFilterChanged(); });
}

ProfilesQuickFilterBar::StageFilter ProfilesQuickFilterBar::nextStage(StageFilter cur) {
    switch (cur) {
    case StageFilter::Any:      return StageFilter::Passed;
    case StageFilter::Passed:   return StageFilter::Failed;
    case StageFilter::Failed:   return StageFilter::Untested;
    case StageFilter::Untested: return StageFilter::Any;
    }
    return StageFilter::Any;
}

QString ProfilesQuickFilterBar::stageToken(StageFilter stage) {
    switch (stage) {
    case StageFilter::Passed:   return QStringLiteral("pass");
    case StageFilter::Failed:   return QStringLiteral("fail");
    case StageFilter::Untested: return QStringLiteral("untested");
    case StageFilter::Any:      return {};
    }
    return {};
}

void ProfilesQuickFilterBar::updateStageButton(QPushButton *btn, const QString &label, StageFilter state) {
    if (!btn) return;
    const QSignalBlocker blocker(btn);
    QString suffix;
    switch (state) {
    case StageFilter::Any:      suffix = tr("Any"); break;
    case StageFilter::Passed:   suffix = QStringLiteral("✓"); break;
    case StageFilter::Failed:   suffix = QStringLiteral("✗"); break;
    case StageFilter::Untested: suffix = QStringLiteral("—"); break;
    }
    btn->setText(QStringLiteral("%1: %2").arg(label, suffix));
    btn->setChecked(state != StageFilter::Any);
}

void ProfilesQuickFilterBar::updateSortDirButton() {
    if (!m_sortDirBtn) return;
    m_sortDirBtn->setText(m_sortDescending ? QStringLiteral("↓") : QStringLiteral("↑"));
    m_sortDirBtn->setToolTip(m_sortDescending ? tr("Sort order: Descending (click to flip)")
                                              : tr("Sort order: Ascending / Best-first (click to flip)"));
}

void ProfilesQuickFilterBar::updateResetEnabled() {
    if (m_resetBtn) {
        m_resetBtn->setEnabled(!filterState().isEmpty());
    }
}

ProfilesFilterProxyModel::FilterState ProfilesQuickFilterBar::filterState() const {
    ProfilesFilterProxyModel::FilterState s = m_baseState;
    s.searchQuery = m_searchEdit ? m_searchEdit->text() : QString();
    s.complianceQuery = m_statusCombo ? m_statusCombo->currentData().toString() : QString();
    s.countryQuery = m_countryCombo ? m_countryCombo->currentData().toString() : QString();
    s.sourceQuery = m_sourceCombo ? m_sourceCombo->currentData().toString() : QString();
    s.pingQuery = composeStageAndThreshold(m_pingStage, m_maxPingEdit ? m_maxPingEdit->text() : QString(), QStringLiteral("<="));
    s.chainQuery = stageToken(m_chainStage);
    s.dlQuery = composeStageAndThreshold(m_speedStage, m_minDlEdit ? m_minDlEdit->text() : QString(), QStringLiteral(">="));
    s.ulQuery = composeStageAndThreshold(StageFilter::Any, m_minUlEdit ? m_minUlEdit->text() : QString(), QStringLiteral(">="));
    s.servicesQuery = stageToken(m_servicesStage);
    return s;
}

void ProfilesQuickFilterBar::setFilterState(const ProfilesFilterProxyModel::FilterState &state) {
    m_baseState = state;

    if (m_searchEdit && m_searchEdit->text() != state.searchQuery) {
        const QSignalBlocker b(m_searchEdit);
        m_searchEdit->setText(state.searchQuery);
    }
    if (m_statusCombo) {
        const QSignalBlocker b(m_statusCombo);
        int idx = m_statusCombo->findData(state.complianceQuery.trimmed().toLower());
        if (idx < 0) idx = 0;
        m_statusCombo->setCurrentIndex(idx);
    }
    if (m_countryCombo) {
        const QSignalBlocker b(m_countryCombo);
        const QString c = state.countryQuery.trimmed().toUpper();
        int idx = c.isEmpty() ? 0 : m_countryCombo->findData(c, Qt::UserRole, Qt::MatchFixedString);
        if (idx < 0 && !c.isEmpty()) {
            m_countryCombo->addItem(c, c);
            idx = m_countryCombo->count() - 1;
        }
        m_countryCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    if (m_sourceCombo) {
        const QSignalBlocker b(m_sourceCombo);
        const QString src = state.sourceQuery.trimmed();
        int idx = src.isEmpty() ? 0 : m_sourceCombo->findData(src, Qt::UserRole, Qt::MatchFixedString);
        if (idx < 0 && !src.isEmpty()) {
            m_sourceCombo->addItem(src, src);
            idx = m_sourceCombo->count() - 1;
        }
        m_sourceCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    const QString pingThreshold = extractStageAndRemainder(
        state.pingQuery, {QStringLiteral("ping"), QStringLiteral("direct_ping")}, m_pingStage);
    if (m_maxPingEdit && m_maxPingEdit->text() != pingThreshold) {
        const QSignalBlocker b(m_maxPingEdit);
        m_maxPingEdit->setText(pingThreshold);
    }

    extractStageAndRemainder(state.chainQuery, {QStringLiteral("chain"), QStringLiteral("chain_ping")}, m_chainStage);

    const QString dlThreshold = extractStageAndRemainder(
        state.dlQuery, {QStringLiteral("dl"), QStringLiteral("speed"), QStringLiteral("min_speed")}, m_speedStage);
    if (m_minDlEdit && m_minDlEdit->text() != dlThreshold) {
        const QSignalBlocker b(m_minDlEdit);
        m_minDlEdit->setText(dlThreshold);
    }

    StageFilter dummyUl = StageFilter::Any;
    const QString ulThreshold = extractStageAndRemainder(state.ulQuery, {QStringLiteral("ul")}, dummyUl);
    if (m_minUlEdit && m_minUlEdit->text() != ulThreshold) {
        const QSignalBlocker b(m_minUlEdit);
        m_minUlEdit->setText(ulThreshold);
    }

    extractStageAndRemainder(
        state.servicesQuery, {QStringLiteral("services"), QStringLiteral("service"), QStringLiteral("service_check")}, m_servicesStage);

    updateStageButton(m_pingBtn, tr("Ping"), m_pingStage);
    updateStageButton(m_chainBtn, tr("Chain"), m_chainStage);
    updateStageButton(m_speedBtn, tr("Speed"), m_speedStage);
    updateStageButton(m_servicesBtn, tr("Services"), m_servicesStage);
    updateResetEnabled();
}

void ProfilesQuickFilterBar::setCountries(const QStringList &countries) {
    if (!m_countryCombo) return;
    const QSignalBlocker b(m_countryCombo);
    const QString cur = m_countryCombo->currentData().toString();
    m_countryCombo->clear();
    m_countryCombo->addItem(tr("All countries"), QString());
    for (const QString &code : countries) {
        const QString norm = code.trimmed().toUpper();
        if (!norm.isEmpty()) m_countryCombo->addItem(norm, norm);
    }
    int idx = cur.isEmpty() ? 0 : m_countryCombo->findData(cur, Qt::UserRole, Qt::MatchFixedString);
    if (idx < 0 && !cur.isEmpty()) {
        m_countryCombo->addItem(cur, cur);
        idx = m_countryCombo->count() - 1;
    }
    m_countryCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ProfilesQuickFilterBar::setSources(const QList<QPair<QString, int>> &sources) {
    if (!m_sourceCombo) return;
    const QSignalBlocker b(m_sourceCombo);
    const QString cur = m_sourceCombo->currentData().toString();
    m_sourceCombo->clear();
    m_sourceCombo->addItem(tr("All sources"), QString());
    for (const auto &entry : sources) {
        const QString &label = entry.first;
        if (label.isEmpty()) continue;
        m_sourceCombo->addItem(QStringLiteral("%1 (%2)").arg(label).arg(entry.second), label);
    }
    int idx = cur.isEmpty() ? 0 : m_sourceCombo->findData(cur, Qt::UserRole, Qt::MatchFixedString);
    if (idx < 0 && !cur.isEmpty()) {
        m_sourceCombo->addItem(cur, cur);
        idx = m_sourceCombo->count() - 1;
    }
    m_sourceCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ProfilesQuickFilterBar::setCounts(int shownCount, int totalCount) {
    if (m_countLabel) {
        m_countLabel->setText(tr("Shown: %1 / %2").arg(shownCount).arg(totalCount));
    }
}

void ProfilesQuickFilterBar::syncSortSelection(SortPreset preset, bool descending) {
    m_sortDescending = descending;
    updateSortDirButton();
    if (m_sortCombo) {
        const QSignalBlocker b(m_sortCombo);
        const int idx = m_sortCombo->findData(static_cast<int>(preset));
        if (idx >= 0) m_sortCombo->setCurrentIndex(idx);
    }
}

void ProfilesQuickFilterBar::setExpanded(bool expanded) {
    m_expanded = expanded;
    if (m_row2Widget) m_row2Widget->setVisible(expanded);
    if (m_moreFiltersBtn && m_moreFiltersBtn->isChecked() != expanded) {
        const QSignalBlocker b(m_moreFiltersBtn);
        m_moreFiltersBtn->setChecked(expanded);
    }
}

void ProfilesQuickFilterBar::emitFilterChanged() {
    const auto s = filterState();
    m_baseState = s;
    updateResetEnabled();
    emit filterStateChanged(s);
}
