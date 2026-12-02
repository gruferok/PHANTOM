#pragma once

#include <QAction>
#include <QApplication>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPair>
#include <QPalette>
#include <QPixmap>
#include <QPolygon>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStringList>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVector>
#include <functional>
#include "include/ui/utils/ProfilesFilterProxyModel.h"
#include "include/ui/utils/ProfilesTableModel.h"

class ProfilesTableFilterHeader : public QHeaderView {
    Q_OBJECT
public:
    explicit ProfilesTableFilterHeader(QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent) {
        setSectionsClickable(true);
        setSortIndicatorShown(true);
        setDefaultAlignment(Qt::AlignHCenter | Qt::AlignTop);

        auto makeEdit = [&](const QString &placeholder, const QString &tooltip = {}) {
            auto *edit = new QLineEdit(this->viewport());
            edit->setPlaceholderText(placeholder);
            if (!tooltip.isEmpty()) edit->setToolTip(tooltip);
            edit->setClearButtonEnabled(true);
            connect(edit, &QLineEdit::textChanged, this, [this](const QString &) {
                emit filtersChanged();
            });
            return edit;
        };

        auto addMenuAction = [&](QLineEdit *edit, const QString &tip, const std::function<void()> &opener) {
            auto *act = edit->addAction(dropdownIcon(), QLineEdit::TrailingPosition);
            act->setToolTip(tip);
            connect(act, &QAction::triggered, this, opener);
        };

        type_filter = makeEdit(tr("Filter..."));
        address_filter = makeEdit(tr("Filter..."), tr("Host/IP or port=443 or port=8000:9000"));
        name_filter = makeEdit(tr("Filter..."));

        test_filter = makeEdit(
            tr("ping<250, dl>=5, NL..."),
            tr("Filter by latency, speed, status, country, or click ▾ for presets & sorting:\n"
               "• ping<250, ping<=150, dl>=10, ul>=2\n"
               "• pass / fail / tested / untested / allpass\n"
               "• Country code (NL, DE, US) or stage:pass"));
        addMenuAction(test_filter, tr("Filter presets & sort"), [this] { showTestFilterMenu(); });

        source_filter = makeEdit(
            tr("Source / repo..."),
            tr("Filter by pool source name, GitHub repository (owner/repo), or subscription link"));
        addMenuAction(source_filter, tr("Pick source or sort"), [this] { showSourceFilterMenu(); });

        markers_filter = makeEdit(
            tr("pass, fail, tested..."),
            tr("Filter by test status and DB stage markers, or click ▾ for presets & compliance sort:\n"
               "• pass / allpass / tested / fail / untested\n"
               "• markers>=2, direct_ping:pass, service_check:fail"));
        addMenuAction(markers_filter, tr("Status presets & sort"), [this] { showMarkersFilterMenu(); });

        country_filter = makeEdit(
            tr("DE, NL..."),
            tr("Filter by country code (e.g. DE, NL, US) or click ▾ to pick from current list"));
        addMenuAction(country_filter, tr("Country filter & sort"), [this] { showCountryFilterMenu(); });

        compliance_filter = makeEdit(
            tr("allpass, >=2..."),
            tr("Filter by compliance / passed stages (allpass, pass, tested, fail, untested, >=2)"));
        addMenuAction(compliance_filter, tr("Compliance presets & sort"), [this] { showComplianceFilterMenu(); });

        ping_filter = makeEdit(
            tr("<200 ms"),
            tr("Max latency in ms (e.g. 200, <150, pass, fail, untested)"));
        addMenuAction(ping_filter, tr("Ping presets & sort"), [this] { showPingFilterMenu(); });

        chain_filter = makeEdit(
            tr("pass/fail"),
            tr("Chain recovery status (pass, fail, untested)"));
        addMenuAction(chain_filter, tr("Chain filter & sort"), [this] { showChainFilterMenu(); });

        dl_filter = makeEdit(
            tr(">=10"),
            tr("Min download speed in Mbps (e.g. 10, >=20, pass, fail)"));
        addMenuAction(dl_filter, tr("Download speed presets & sort"), [this] { showDlFilterMenu(); });

        ul_filter = makeEdit(
            tr(">=2"),
            tr("Min upload speed in Mbps (e.g. 2, >=10, pass, fail)"));
        addMenuAction(ul_filter, tr("Upload speed presets & sort"), [this] { showUlFilterMenu(); });

        services_filter = makeEdit(
            tr("OK / 403"),
            tr("Service checks status or error text (pass, fail, untested, 403, AI Studio)"));
        addMenuAction(services_filter, tr("Service check presets & sort"), [this] { showServicesFilterMenu(); });

        for (QLineEdit *edit : filterEdits()) edit->installEventFilter(this);

        connect(this, &QHeaderView::sectionResized, this, &ProfilesTableFilterHeader::adjustPositions);
        connect(this, &QHeaderView::sectionMoved, this, &ProfilesTableFilterHeader::adjustPositions);
        setFiltersVisible(false);
    }

    ProfilesFilterProxyModel::FilterState filterState() const {
        ProfilesFilterProxyModel::FilterState s;
        s.searchQuery = m_preservedSearchQuery;
        s.type = type_filter->text();
        s.address = address_filter->text();
        s.name = name_filter->text();
        s.testQuery = test_filter->text();
        s.sourceQuery = source_filter->text();
        s.markersQuery = markers_filter->text();
        s.countryQuery = country_filter->text();
        s.complianceQuery = compliance_filter->text();
        s.pingQuery = ping_filter->text();
        s.chainQuery = chain_filter->text();
        s.dlQuery = dl_filter->text();
        s.ulQuery = ul_filter->text();
        s.servicesQuery = services_filter->text();
        return s;
    }

    void setFilterState(const ProfilesFilterProxyModel::FilterState &s) {
        m_preservedSearchQuery = s.searchQuery;
        auto setQuiet = [](QLineEdit *edit, const QString &val) {
            if (!edit || edit->text() == val) return;
            const QSignalBlocker blocker(edit);
            edit->setText(val);
        };
        setQuiet(type_filter, s.type);
        setQuiet(address_filter, s.address);
        setQuiet(name_filter, s.name);
        setQuiet(test_filter, s.testQuery);
        setQuiet(source_filter, s.sourceQuery);
        setQuiet(markers_filter, s.markersQuery);
        setQuiet(country_filter, s.countryQuery);
        setQuiet(compliance_filter, s.complianceQuery);
        setQuiet(ping_filter, s.pingQuery);
        setQuiet(chain_filter, s.chainQuery);
        setQuiet(dl_filter, s.dlQuery);
        setQuiet(ul_filter, s.ulQuery);
        setQuiet(services_filter, s.servicesQuery);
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
        if (!edit) edit = name_filter;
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
        if (!visible && focused) {
            m_lastFilterColumn = columnOf(focused);
            emit lastFilterColumnChanged(m_lastFilterColumn);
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
        if (!address_filter || count() < ProfilesTableModel::ColumnCount) {
            return;
        }
        const int editHeight = 24;
        const int topPos = height() - editHeight - 4;
        auto place = [&](QLineEdit *edit, int section) {
            if (!edit) return;
            const int w = sectionSize(section);
            if (!m_filtersVisible || isSectionHidden(section) || w < 24) {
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
        place(country_filter, ProfilesTableModel::ColCountry);
        place(compliance_filter, ProfilesTableModel::ColCompliance);
        place(ping_filter, ProfilesTableModel::ColPing);
        place(chain_filter, ProfilesTableModel::ColChain);
        place(dl_filter, ProfilesTableModel::ColDownload);
        place(ul_filter, ProfilesTableModel::ColUpload);
        place(services_filter, ProfilesTableModel::ColServices);
    }

signals:
    void filtersChanged();
    // Requests sorting a specific column; sortOption meaning depends on column:
    //   ColTestResult: Configs::testBy int (0=latency, 1=dlSpeed, 2=ulSpeed, 3=ipOut)
    //   Other columns: 0=default/best-first, 1=reversed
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

    static void setSinglePreset(QLineEdit *edit, const QString &val, bool checked) {
        edit->setText(checked ? val : QString());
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
                        setSinglePreset(source_filter, srcName, checked);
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
        connect(menu.addAction(tr("Best compliance first")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColTestMarkers, 0);
        });
        connect(menu.addAction(tr("Worst compliance first")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColTestMarkers, 1);
        });

        if (!markers_filter->text().isEmpty()) {
            menu.addSeparator();
            auto *clearAct = menu.addAction(tr("Clear filter"));
            connect(clearAct, &QAction::triggered, markers_filter, &QLineEdit::clear);
        }
        menu.exec(markers_filter->mapToGlobal(QPoint(0, markers_filter->height())));
    }

    void showCountryFilterMenu() {
        QMenu menu(this);
        connect(menu.addAction(tr("Sort By Country (A → Z)")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColCountry, 0);
        });
        connect(menu.addAction(tr("Sort By Country (Z → A)")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColCountry, 1);
        });
        if (m_countryProvider) {
            const QStringList countries = m_countryProvider();
            if (!countries.isEmpty()) {
                menu.addSeparator();
                const int limit = qMin(static_cast<int>(countries.size()), 30);
                for (int i = 0; i < limit; ++i) {
                    const QString &code = countries[i];
                    auto *act = menu.addAction(code);
                    act->setCheckable(true);
                    act->setChecked(country_filter->text().compare(code, Qt::CaseInsensitive) == 0);
                    connect(act, &QAction::triggered, this, [this, code](bool checked) {
                        setSinglePreset(country_filter, code, checked);
                    });
                }
            }
        }
        if (!country_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, country_filter, &QLineEdit::clear);
        }
        menu.exec(country_filter->mapToGlobal(QPoint(0, country_filter->height())));
    }

    void showComplianceFilterMenu() {
        QMenu menu(this);
        auto addP = [&](const QString &label, const QString &val) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(compliance_filter->text().trimmed().compare(val, Qt::CaseInsensitive) == 0);
            connect(act, &QAction::triggered, this, [this, val](bool checked) {
                setSinglePreset(compliance_filter, val, checked);
            });
        };
        addP(tr("All stages passed (allpass)"), QStringLiteral("allpass"));
        addP(tr("Passed (pass)"), QStringLiteral("pass"));
        addP(tr("Tested only (tested)"), QStringLiteral("tested"));
        addP(tr("Failed (fail)"), QStringLiteral("fail"));
        addP(tr("Not tested (untested)"), QStringLiteral("untested"));
        menu.addSeparator();
        connect(menu.addAction(tr("Best compliance first")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColCompliance, 0);
        });
        connect(menu.addAction(tr("Worst compliance first")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColCompliance, 1);
        });
        if (!compliance_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, compliance_filter, &QLineEdit::clear);
        }
        menu.exec(compliance_filter->mapToGlobal(QPoint(0, compliance_filter->height())));
    }

    void showPingFilterMenu() {
        QMenu menu(this);
        auto addP = [&](const QString &label, const QString &val) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(ping_filter->text().trimmed().compare(val, Qt::CaseInsensitive) == 0);
            connect(act, &QAction::triggered, this, [this, val](bool checked) {
                setSinglePreset(ping_filter, val, checked);
            });
        };
        addP(tr("Ping < 100 ms"), QStringLiteral("<100"));
        addP(tr("Ping < 200 ms"), QStringLiteral("<200"));
        addP(tr("Ping < 500 ms"), QStringLiteral("<500"));
        addP(tr("Passed (pass)"), QStringLiteral("pass"));
        addP(tr("Failed (fail)"), QStringLiteral("fail"));
        addP(tr("Not tested (untested)"), QStringLiteral("untested"));
        menu.addSeparator();
        connect(menu.addAction(tr("Sort: Fastest Ping First")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColPing, 0);
        });
        connect(menu.addAction(tr("Sort: Slowest Ping First")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColPing, 1);
        });
        if (!ping_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, ping_filter, &QLineEdit::clear);
        }
        menu.exec(ping_filter->mapToGlobal(QPoint(0, ping_filter->height())));
    }

    void showChainFilterMenu() {
        QMenu menu(this);
        auto addP = [&](const QString &label, const QString &val) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(chain_filter->text().trimmed().compare(val, Qt::CaseInsensitive) == 0);
            connect(act, &QAction::triggered, this, [this, val](bool checked) {
                setSinglePreset(chain_filter, val, checked);
            });
        };
        addP(tr("Chain passed (pass)"), QStringLiteral("pass"));
        addP(tr("Chain failed (fail)"), QStringLiteral("fail"));
        addP(tr("Not tested (untested)"), QStringLiteral("untested"));
        menu.addSeparator();
        connect(menu.addAction(tr("Sort By Chain (Best First)")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColChain, 0);
        });
        if (!chain_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, chain_filter, &QLineEdit::clear);
        }
        menu.exec(chain_filter->mapToGlobal(QPoint(0, chain_filter->height())));
    }

    void showDlFilterMenu() {
        QMenu menu(this);
        auto addP = [&](const QString &label, const QString &val) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(dl_filter->text().trimmed().compare(val, Qt::CaseInsensitive) == 0);
            connect(act, &QAction::triggered, this, [this, val](bool checked) {
                setSinglePreset(dl_filter, val, checked);
            });
        };
        addP(tr("Download >= 5 Mbps"), QStringLiteral(">=5"));
        addP(tr("Download >= 20 Mbps"), QStringLiteral(">=20"));
        addP(tr("Download >= 50 Mbps"), QStringLiteral(">=50"));
        addP(tr("Download >= 100 Mbps"), QStringLiteral(">=100"));
        addP(tr("Failed (fail)"), QStringLiteral("fail"));
        menu.addSeparator();
        connect(menu.addAction(tr("Sort: Fastest Download First")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColDownload, 0);
        });
        if (!dl_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, dl_filter, &QLineEdit::clear);
        }
        menu.exec(dl_filter->mapToGlobal(QPoint(0, dl_filter->height())));
    }

    void showUlFilterMenu() {
        QMenu menu(this);
        auto addP = [&](const QString &label, const QString &val) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(ul_filter->text().trimmed().compare(val, Qt::CaseInsensitive) == 0);
            connect(act, &QAction::triggered, this, [this, val](bool checked) {
                setSinglePreset(ul_filter, val, checked);
            });
        };
        addP(tr("Upload >= 2 Mbps"), QStringLiteral(">=2"));
        addP(tr("Upload >= 10 Mbps"), QStringLiteral(">=10"));
        addP(tr("Upload >= 25 Mbps"), QStringLiteral(">=25"));
        addP(tr("Failed (fail)"), QStringLiteral("fail"));
        menu.addSeparator();
        connect(menu.addAction(tr("Sort: Fastest Upload First")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColUpload, 0);
        });
        if (!ul_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, ul_filter, &QLineEdit::clear);
        }
        menu.exec(ul_filter->mapToGlobal(QPoint(0, ul_filter->height())));
    }

    void showServicesFilterMenu() {
        QMenu menu(this);
        auto addP = [&](const QString &label, const QString &val) {
            auto *act = menu.addAction(label);
            act->setCheckable(true);
            act->setChecked(services_filter->text().trimmed().compare(val, Qt::CaseInsensitive) == 0);
            connect(act, &QAction::triggered, this, [this, val](bool checked) {
                setSinglePreset(services_filter, val, checked);
            });
        };
        addP(tr("Services passed (pass)"), QStringLiteral("pass"));
        addP(tr("Services failed (fail)"), QStringLiteral("fail"));
        addP(tr("Not tested (untested)"), QStringLiteral("untested"));
        menu.addSeparator();
        connect(menu.addAction(tr("Sort By Services (Passed First)")), &QAction::triggered, this, [this] {
            emit sortRequested(ProfilesTableModel::ColServices, 0);
        });
        if (!services_filter->text().isEmpty()) {
            menu.addSeparator();
            connect(menu.addAction(tr("Clear filter")), &QAction::triggered, services_filter, &QLineEdit::clear);
        }
        menu.exec(services_filter->mapToGlobal(QPoint(0, services_filter->height())));
    }

    QVector<QLineEdit*> filterEdits() const {
        return {type_filter, address_filter, name_filter, test_filter, source_filter,
                markers_filter, country_filter, compliance_filter, ping_filter,
                chain_filter, dl_filter, ul_filter, services_filter};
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
            if (edit && edit->hasFocus()) return edit;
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
        case ProfilesTableModel::ColCountry:     return country_filter;
        case ProfilesTableModel::ColCompliance:  return compliance_filter;
        case ProfilesTableModel::ColPing:        return ping_filter;
        case ProfilesTableModel::ColChain:       return chain_filter;
        case ProfilesTableModel::ColDownload:    return dl_filter;
        case ProfilesTableModel::ColUpload:      return ul_filter;
        case ProfilesTableModel::ColServices:    return services_filter;
        default:                                 return nullptr;
        }
    }

    int columnOf(QLineEdit *edit) const {
        if (edit == type_filter)       return ProfilesTableModel::ColType;
        if (edit == address_filter)    return ProfilesTableModel::ColAddress;
        if (edit == name_filter)       return ProfilesTableModel::ColName;
        if (edit == test_filter)       return ProfilesTableModel::ColTestResult;
        if (edit == source_filter)     return ProfilesTableModel::ColSource;
        if (edit == markers_filter)    return ProfilesTableModel::ColTestMarkers;
        if (edit == country_filter)    return ProfilesTableModel::ColCountry;
        if (edit == compliance_filter) return ProfilesTableModel::ColCompliance;
        if (edit == ping_filter)       return ProfilesTableModel::ColPing;
        if (edit == chain_filter)      return ProfilesTableModel::ColChain;
        if (edit == dl_filter)         return ProfilesTableModel::ColDownload;
        if (edit == ul_filter)         return ProfilesTableModel::ColUpload;
        if (edit == services_filter)   return ProfilesTableModel::ColServices;
        return -1;
    }

    QLineEdit* type_filter = nullptr;
    QLineEdit* address_filter = nullptr;
    QLineEdit* name_filter = nullptr;
    QLineEdit* test_filter = nullptr;
    QLineEdit* source_filter = nullptr;
    QLineEdit* markers_filter = nullptr;
    QLineEdit* country_filter = nullptr;
    QLineEdit* compliance_filter = nullptr;
    QLineEdit* ping_filter = nullptr;
    QLineEdit* chain_filter = nullptr;
    QLineEdit* dl_filter = nullptr;
    QLineEdit* ul_filter = nullptr;
    QLineEdit* services_filter = nullptr;
    std::function<QStringList()> m_countryProvider;
    std::function<QList<QPair<QString, int>>()> m_sourceProvider;
    std::function<QList<QPair<QString, QString>>()> m_stageProvider;
    bool m_filtersVisible = false;
    QString m_preservedSearchQuery;
    int m_lastFilterColumn = ProfilesTableModel::ColName;
};
