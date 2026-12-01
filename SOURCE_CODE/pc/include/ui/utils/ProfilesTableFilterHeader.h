#pragma once

#include <QAction>
#include <QApplication>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPair>
#include <QStringList>
#include <QMenu>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPolygon>
#include <QRegularExpression>
#include <QScrollBar>
#include <QToolButton>
#include <QVector>
#include <functional>
#include "include/ui/utils/ProfilesTableModel.h"

class ProfilesTableFilterHeader : public QHeaderView {
    Q_OBJECT
public:
    explicit ProfilesTableFilterHeader(QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent) {
        setSectionsClickable(true);
        setSortIndicatorShown(true);
        setDefaultAlignment(Qt::AlignHCenter | Qt::AlignTop);

        type_filter = new QLineEdit(this->viewport());
        type_filter->setPlaceholderText(tr("Filter..."));
        type_filter->setClearButtonEnabled(true);
        connect(type_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            emit typeFilterChanged(text);
        });

        address_filter = new QLineEdit(this->viewport());
        address_filter->setPlaceholderText(tr("Filter..."));
        address_filter->setToolTip(tr("Host/IP or port=443 or port=8000:9000"));
        address_filter->setClearButtonEnabled(true);
        connect(address_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            emit addressFilterChanged(text);
        });

        name_filter = new QLineEdit(this->viewport());
        name_filter->setPlaceholderText(tr("Filter..."));
        name_filter->setClearButtonEnabled(true);
        connect(name_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            emit nameFilterChanged(text);
        });

        test_filter = new QLineEdit(this->viewport());
        test_filter->setPlaceholderText(tr("Ping<250, dl>=5, NL..."));
        test_filter->setToolTip(tr(
            "Filter by latency, speed, status, country, or click ▾ for presets & sorting:\n"
            "• ping<250, ping<=150, dl>=10, ul>=2\n"
            "• pass / fail / tested / untested / allpass\n"
            "• Country code (NL, DE, US) or stage:pass"));
        test_filter->setClearButtonEnabled(true);
        auto *testPresetAct = test_filter->addAction(dropdownIcon(), QLineEdit::TrailingPosition);
        testPresetAct->setToolTip(tr("Filter presets & sort"));
        connect(testPresetAct, &QAction::triggered, this, [this] { showTestFilterMenu(); });
        connect(test_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            emit testFilterChanged(text);
        });

        source_filter = new QLineEdit(this->viewport());
        source_filter->setPlaceholderText(tr("Source / repo..."));
        source_filter->setToolTip(tr("Filter by pool source name, GitHub repository (owner/repo), or subscription link"));
        source_filter->setClearButtonEnabled(true);
        auto *sourcePresetAct = source_filter->addAction(dropdownIcon(), QLineEdit::TrailingPosition);
        sourcePresetAct->setToolTip(tr("Pick source or sort"));
        connect(sourcePresetAct, &QAction::triggered, this, [this] { showSourceFilterMenu(); });
        connect(source_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            emit sourceFilterChanged(text);
        });

        markers_filter = new QLineEdit(this->viewport());
        markers_filter->setPlaceholderText(tr("pass, fail, tested..."));
        markers_filter->setToolTip(tr(
            "Filter by test status and DB stage markers, or click ▾ for presets & compliance sort:\n"
            "• pass / allpass / tested / fail / untested\n"
            "• markers>=2, direct_ping:pass, service_check:fail"));
        markers_filter->setClearButtonEnabled(true);
        auto *markersPresetAct = markers_filter->addAction(dropdownIcon(), QLineEdit::TrailingPosition);
        markersPresetAct->setToolTip(tr("Status presets & sort"));
        connect(markersPresetAct, &QAction::triggered, this, [this] { showMarkersFilterMenu(); });
        connect(markers_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            emit markersFilterChanged(text);
        });

        for (QLineEdit *edit : filterEdits()) edit->installEventFilter(this);

        connect(this, &QHeaderView::sectionResized, this, &ProfilesTableFilterHeader::adjustPositions);
        connect(this, &QHeaderView::sectionMoved, this, &ProfilesTableFilterHeader::adjustPositions);
        setFiltersVisible(false);
    }

    void setCountryProvider(std::function<QStringList()> provider) {
        m_countryProvider = std::move(provider);
    }

    void setSourceProvider(std::function<QList<QPair<QString, int>>()> provider) {
        m_sourceProvider = std::move(provider);
    }

    void setStageProvider(std::function<QList<QPair<QString, QString>>()> provider) {
        m_stageProvider = std::move(provider);
    }

    // Which filter field gets focus when the row opens; out of range means Name.
    void setLastFilterColumn(int column) {
        m_lastFilterColumn = editForColumn(column) ? column : ProfilesTableModel::ColName;
    }

    bool filtersVisible() const { return m_filtersVisible; }

    void focusLastFilterField() {
        if (!m_filtersVisible) return;
        QLineEdit *edit = editForColumn(m_lastFilterColumn);
        edit->setFocus(Qt::OtherFocusReason);
        edit->end(false);
    }

    QSize sizeHint() const override {
        QSize s = QHeaderView::sizeHint();
        if (m_filtersVisible) {
            s.setHeight(s.height() + 32);
        }
        return s;
    }

protected:
    void updateGeometries() override {
        QHeaderView::updateGeometries();
        adjustPositions();
    }

    bool eventFilter(QObject *obj, QEvent *event) override {
        if (!qobject_cast<QLineEdit*>(obj)) return QHeaderView::eventFilter(obj, event);
        if (event->type() == QEvent::ShortcutOverride) {
            if (!isTextEditingKey(static_cast<QKeyEvent*>(event))) {
                return QHeaderView::eventFilter(obj, event);
            }
            event->accept();
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            switch (static_cast<QKeyEvent*>(event)->key()) {
            case Qt::Key_Escape:
                emit closeRequested();
                return true;
            case Qt::Key_Down:
                emit focusTableRequested(true);
                return true;
            default:
                break;
            }
        }
        return QHeaderView::eventFilter(obj, event);
    }

public slots:
    void setFiltersVisible(bool visible) {
        m_filtersVisible = visible;
        QLineEdit *focused = focusedEdit();
        if (!visible) {
            if (focused) {
                m_lastFilterColumn = columnOf(focused);
                emit lastFilterColumnChanged(m_lastFilterColumn);
            }
            for (QLineEdit *edit : filterEdits()) edit->clear();
        }
        if (auto btn = qobject_cast<QToolButton*>(sender())) {
            btn->setToolTip(QString("%1\n%2").arg(
                visible ? tr("Disable Filter") : tr("Enable Filter"),
                QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText)));
        }
        adjustPositions();
        emit geometriesChanged();
        if (visible) focusLastFilterField();
        else if (focused) emit focusTableRequested(false);
    }

    void adjustPositions() {
        if (!address_filter || !name_filter || !type_filter || !test_filter ||
            !source_filter || !markers_filter || count() < ProfilesTableModel::ColumnCount) {
            return;
        }
        const int editHeight = 24;
        const int topPos = height() - editHeight - 4;
        auto place = [&](QLineEdit *edit, int section) {
            const int w = sectionSize(section);
            if (!m_filtersVisible || isSectionHidden(section) || w < 16) {
                edit->setVisible(false);
                return;
            }
            edit->setGeometry(sectionViewportPosition(section) + 2, topPos, w - 4, editHeight);
            edit->setVisible(true);
        };
        place(type_filter, ProfilesTableModel::ColType);
        place(address_filter, ProfilesTableModel::ColAddress);
        place(name_filter, ProfilesTableModel::ColName);
        place(test_filter, ProfilesTableModel::ColTestResult);
        place(source_filter, ProfilesTableModel::ColSource);
        place(markers_filter, ProfilesTableModel::ColTestMarkers);
    }

signals:
    void typeFilterChanged(const QString &text);
    void addressFilterChanged(const QString &text);
    void nameFilterChanged(const QString &text);
    void testFilterChanged(const QString &text);
    void sourceFilterChanged(const QString &text);
    void markersFilterChanged(const QString &text);
    // Requests sorting a specific column; sortOption meaning depends on column:
    //   ColTestResult: Configs::testBy int (0=latency, 1=dlSpeed, 2=ulSpeed, 3=ipOut)
    //   ColSource / ColTestMarkers: 0=ascending/best-first, 1=descending/worst-first
    void sortRequested(int column, int sortOption);
    void focusTableRequested(bool selectFirst);
    void lastFilterColumnChanged(int column);
    void closeRequested();

private:
    static QIcon dropdownIcon() {
        QPixmap pm(12, 12);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QApplication::palette().color(QPalette::PlaceholderText));
        QPolygon tri;
        tri << QPoint(2, 4) << QPoint(10, 4) << QPoint(6, 9);
        p.drawPolygon(tri);
        return QIcon(pm);
    }

    static QStringList splitTokens(const QString &text) {
        return text.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
    }

    static void replaceTokenGroup(QLineEdit *edit, const QStringList &conflictPatterns, const QString &newToken) {
        QStringList tokens = splitTokens(edit->text());
        QStringList kept;
        kept.reserve(tokens.size() + 1);
        for (const QString &tok : tokens) {
            const QString lower = tok.toLower();
            bool conflict = false;
            for (const QString &pat : conflictPatterns) {
                if (pat.endsWith('*')) {
                    const QString prefix = pat.left(pat.size() - 1);
                    if (lower.startsWith(prefix)) {
                        conflict = true;
                        break;
                    }
                } else if (lower == pat) {
                    conflict = true;
                    break;
                }
            }
            if (!conflict) kept.append(tok);
        }
        if (!newToken.isEmpty()) kept.append(newToken);
        edit->setText(kept.join(QLatin1Char(' ')));
        edit->setFocus(Qt::OtherFocusReason);
    }

    void showTestFilterMenu() {
        QMenu menu(this);
        const QStringList pingGroup{QStringLiteral("ping*"), QStringLiteral("latency*")};
        const QStringList dlGroup{QStringLiteral("dl*"), QStringLiteral("speed*")};
        const QStringList ulGroup{QStringLiteral("ul*")};
        const QStringList statusGroup{QStringLiteral("pass"), QStringLiteral("ok"), QStringLiteral("alive"),
                                      QStringLiteral("fail"), QStringLiteral("dead"),
                                      QStringLiteral("untested"), QStringLiteral("tested"), QStringLiteral("allpass")};
        const QStringList activeTokens = splitTokens(test_filter->text().toLower());

        auto addTokenAction = [&](QMenu *target, const QString &label, const QString &token,
                                  const QStringList &group) {
            auto *act = target->addAction(label);
            act->setCheckable(true);
            act->setChecked(activeTokens.contains(token.toLower()));
            connect(act, &QAction::triggered, this, [this, group, token](bool checked) {
                replaceTokenGroup(test_filter, group, checked ? token : QString());
            });
        };

        auto *lblPing = menu.addAction(tr("Filter by Ping:"));
        lblPing->setEnabled(false);
        addTokenAction(&menu, tr("Ping < 100 ms"), QStringLiteral("ping<100"), pingGroup);
        addTokenAction(&menu, tr("Ping < 200 ms"), QStringLiteral("ping<200"), pingGroup);
        addTokenAction(&menu, tr("Ping < 500 ms"), QStringLiteral("ping<500"), pingGroup);

        menu.addSeparator();
        auto *lblSpeed = menu.addAction(tr("Filter by Speed:"));
        lblSpeed->setEnabled(false);
        addTokenAction(&menu, tr("Download >= 5 Mbps"), QStringLiteral("dl>=5"), dlGroup);
        addTokenAction(&menu, tr("Download >= 20 Mbps"), QStringLiteral("dl>=20"), dlGroup);
        addTokenAction(&menu, tr("Download >= 50 Mbps"), QStringLiteral("dl>=50"), dlGroup);
        addTokenAction(&menu, tr("Upload >= 2 Mbps"), QStringLiteral("ul>=2"), ulGroup);
        addTokenAction(&menu, tr("Upload >= 10 Mbps"), QStringLiteral("ul>=10"), ulGroup);

        menu.addSeparator();
        auto *lblStatus = menu.addAction(tr("Filter by Status:"));
        lblStatus->setEnabled(false);
        addTokenAction(&menu, tr("Alive / Passed (pass)"), QStringLiteral("pass"), statusGroup);
        addTokenAction(&menu, tr("Tested only (tested)"), QStringLiteral("tested"), statusGroup);
        addTokenAction(&menu, tr("Failed (fail)"), QStringLiteral("fail"), statusGroup);
        addTokenAction(&menu, tr("Not tested (untested)"), QStringLiteral("untested"), statusGroup);

        if (m_countryProvider) {
            const QStringList countries = m_countryProvider();
            if (!countries.isEmpty()) {
                auto *countryMenu = menu.addMenu(tr("Country"));
                const int limit = qMin(static_cast<int>(countries.size()), 25);
                for (int i = 0; i < limit; ++i) {
                    const QString &code = countries[i];
                    const QString token = QStringLiteral("country:%1").arg(code);
                    auto *act = countryMenu->addAction(code);
                    act->setCheckable(true);
                    act->setChecked(activeTokens.contains(token.toLower()) || activeTokens.contains(code.toLower()));
                    connect(act, &QAction::triggered, this, [this, token, code](bool checked) {
                        replaceTokenGroup(test_filter, {QStringLiteral("country:*"), code.toLower()},
                                          checked ? token : QString());
                    });
                }
            }
        }

        menu.addSeparator();
        auto *lblSort = menu.addAction(tr("Sort By:"));
        lblSort->setEnabled(false);
        auto addSort = [&](const QString &label, int option) {
            auto *act = menu.addAction(label);
            connect(act, &QAction::triggered, this, [this, option] {
                emit sortRequested(ProfilesTableModel::ColTestResult, option);
            });
        };
        addSort(tr("Latency (Ping)"), 0);
        addSort(tr("Download Speed"), 1);
        addSort(tr("Upload Speed"), 2);
        addSort(tr("Out IP"), 3);

        if (!test_filter->text().isEmpty()) {
            menu.addSeparator();
            auto *clearAct = menu.addAction(tr("Clear filter"));
            connect(clearAct, &QAction::triggered, test_filter, &QLineEdit::clear);
        }
        menu.exec(test_filter->mapToGlobal(QPoint(0, test_filter->height())));
    }

    void showSourceFilterMenu() {
        QMenu menu(this);
        auto *lblSort = menu.addAction(tr("Sort By Source:"));
        lblSort->setEnabled(false);
        auto *sortAsc = menu.addAction(tr("Source (A → Z)"));
        connect(sortAsc, &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColSource, 0);
        });
        auto *sortDesc = menu.addAction(tr("Source (Z → A)"));
        connect(sortDesc, &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColSource, 1);
        });

        if (m_sourceProvider) {
            const auto sources = m_sourceProvider();
            if (!sources.isEmpty()) {
                menu.addSeparator();
                auto *lblPick = menu.addAction(tr("Filter by Subscription / Repo:"));
                lblPick->setEnabled(false);
                const int limit = qMin(static_cast<int>(sources.size()), 30);
                for (int i = 0; i < limit; ++i) {
                    const QString &srcName = sources[i].first;
                    const int count = sources[i].second;
                    auto *act = menu.addAction(QStringLiteral("%1 (%2)").arg(srcName).arg(count));
                    act->setCheckable(true);
                    act->setChecked(source_filter->text().compare(srcName, Qt::CaseInsensitive) == 0);
                    connect(act, &QAction::triggered, this, [this, srcName](bool checked) {
                        source_filter->setText(checked ? srcName : QString());
                        source_filter->setFocus(Qt::OtherFocusReason);
                    });
                }
            }
        }

        if (!source_filter->text().isEmpty()) {
            menu.addSeparator();
            auto *clearAct = menu.addAction(tr("Clear filter"));
            connect(clearAct, &QAction::triggered, source_filter, &QLineEdit::clear);
        }
        menu.exec(source_filter->mapToGlobal(QPoint(0, source_filter->height())));
    }

    void showMarkersFilterMenu() {
        QMenu menu(this);
        const QStringList statusGroup{QStringLiteral("pass"), QStringLiteral("ok"), QStringLiteral("alive"),
                                      QStringLiteral("fail"), QStringLiteral("dead"),
                                      QStringLiteral("untested"), QStringLiteral("tested"), QStringLiteral("allpass")};
        const QStringList activeTokens = splitTokens(markers_filter->text().toLower());

        auto addStatus = [&](const QString &label, const QString &token) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(activeTokens.contains(token));
            connect(act, &QAction::triggered, this, [this, statusGroup, token](bool checked) {
                replaceTokenGroup(markers_filter, statusGroup, checked ? token : QString());
            });
        };

        auto *lblStatus = menu.addAction(tr("Filter by Test Status:"));
        lblStatus->setEnabled(false);
        addStatus(tr("Passed (pass)"), QStringLiteral("pass"));
        addStatus(tr("All stages passed (allpass)"), QStringLiteral("allpass"));
        addStatus(tr("Tested only (tested)"), QStringLiteral("tested"));
        addStatus(tr("Failed (fail)"), QStringLiteral("fail"));
        addStatus(tr("Not tested (untested)"), QStringLiteral("untested"));

        if (m_stageProvider) {
            const auto stages = m_stageProvider();
            if (!stages.isEmpty()) {
                auto *stageMenu = menu.addMenu(tr("Filter by Stage"));
                for (const auto &st : stages) {
                    const QString passTok = st.first + QStringLiteral(":pass");
                    const QString failTok = st.first + QStringLiteral(":fail");
                    const QString stagePrefix = st.first.toLower() + QStringLiteral(":*");
                    auto *pAct = stageMenu->addAction(QStringLiteral("✓ %1").arg(st.second));
                    pAct->setCheckable(true);
                    pAct->setChecked(activeTokens.contains(passTok.toLower()));
                    connect(pAct, &QAction::triggered, this, [this, stagePrefix, passTok](bool checked) {
                        replaceTokenGroup(markers_filter, {stagePrefix}, checked ? passTok : QString());
                    });
                    auto *fAct = stageMenu->addAction(QStringLiteral("✗ %1").arg(st.second));
                    fAct->setCheckable(true);
                    fAct->setChecked(activeTokens.contains(failTok.toLower()));
                    connect(fAct, &QAction::triggered, this, [this, stagePrefix, failTok](bool checked) {
                        replaceTokenGroup(markers_filter, {stagePrefix}, checked ? failTok : QString());
                    });
                }
            }
        }

        menu.addSeparator();
        auto *lblSort = menu.addAction(tr("Sort By Compliance:"));
        lblSort->setEnabled(false);
        auto *bestAct = menu.addAction(tr("Best compliance first"));
        connect(bestAct, &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColTestMarkers, 0);
        });
        auto *worstAct = menu.addAction(tr("Worst compliance first"));
        connect(worstAct, &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColTestMarkers, 1);
        });

        if (!markers_filter->text().isEmpty()) {
            menu.addSeparator();
            auto *clearAct = menu.addAction(tr("Clear filter"));
            connect(clearAct, &QAction::triggered, markers_filter, &QLineEdit::clear);
        }
        menu.exec(markers_filter->mapToGlobal(QPoint(0, markers_filter->height())));
    }

    QVector<QLineEdit*> filterEdits() const {
        return {type_filter, address_filter, name_filter, test_filter, source_filter, markers_filter};
    }

    static bool isTextEditingKey(QKeyEvent *key) {
        if (!(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            return key->key() < Qt::Key_F1 || key->key() > Qt::Key_F35;
        }
        for (auto standard : {QKeySequence::SelectAll, QKeySequence::Copy, QKeySequence::Cut,
                              QKeySequence::Paste, QKeySequence::Undo, QKeySequence::Redo,
                              QKeySequence::MoveToStartOfLine, QKeySequence::MoveToEndOfLine,
                              QKeySequence::SelectStartOfLine, QKeySequence::SelectEndOfLine,
                              QKeySequence::DeleteStartOfWord, QKeySequence::DeleteEndOfWord}) {
            if (key->matches(standard)) return true;
        }
        return false;
    }

    QLineEdit *focusedEdit() const {
        for (QLineEdit *edit : filterEdits()) {
            if (edit->hasFocus()) return edit;
        }
        return nullptr;
    }

    QLineEdit *editForColumn(int column) const {
        switch (column) {
        case ProfilesTableModel::ColType:        return type_filter;
        case ProfilesTableModel::ColAddress:     return address_filter;
        case ProfilesTableModel::ColName:        return name_filter;
        case ProfilesTableModel::ColTestResult:  return test_filter;
        case ProfilesTableModel::ColSource:      return source_filter;
        case ProfilesTableModel::ColTestMarkers: return markers_filter;
        default:                                 return nullptr;
        }
    }

    int columnOf(QLineEdit *edit) const {
        if (edit == type_filter)    return ProfilesTableModel::ColType;
        if (edit == address_filter) return ProfilesTableModel::ColAddress;
        if (edit == name_filter)    return ProfilesTableModel::ColName;
        if (edit == test_filter)    return ProfilesTableModel::ColTestResult;
        if (edit == source_filter)  return ProfilesTableModel::ColSource;
        if (edit == markers_filter) return ProfilesTableModel::ColTestMarkers;
        return -1;
    }

    QLineEdit* type_filter;
    QLineEdit* address_filter;
    QLineEdit* name_filter;
    QLineEdit* test_filter;
    QLineEdit* source_filter;
    QLineEdit* markers_filter;
    std::function<QStringList()> m_countryProvider;
    std::function<QList<QPair<QString, int>>()> m_sourceProvider;
    std::function<QList<QPair<QString, QString>>()> m_stageProvider;
    bool m_filtersVisible = false;
    int m_lastFilterColumn = ProfilesTableModel::ColName;
};
