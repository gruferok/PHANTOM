#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QSortFilterProxyModel;
class QStringListModel;
class QTimer;

// Picks one outbound out of every profile the app knows about.
//
// A plain QComboBox cannot do this job here. The list is "[Group] Profile name" for every
// profile in every group, and a real pool holds six figures of them: filling a QComboBox
// means one QStandardItem per entry, which costs seconds of startup and a great deal of
// memory, and scrolling a list that long to find one server is not a way to choose anything.
//
// So the labels live in a QStringListModel - a QStringList, no per-item objects - and a filter
// line narrows them. Selection is reported by outbound id rather than by row, because the
// rows the user sees are the filtered ones and their numbers mean nothing outside this widget.
class OutboundPicker : public QWidget {
    Q_OBJECT

public:
    // `options` are (label, outbound id) pairs, in the order they should be offered.
    explicit OutboundPicker(QWidget* parent, const QList<QPair<QString, int>>& options);

    [[nodiscard]] int currentID() const { return currentID_; }

    // The label of the current selection, or an empty string when nothing is selected.
    [[nodiscard]] QString currentLabel() const;

    // Selects the entry carrying `id`. Does nothing if no entry does, and emits nothing:
    // this is for restoring a stored value, not for reporting a choice.
    void setCurrentID(int id);

signals:
    // Emitted only for a choice the user made.
    void outboundChanged(int id);

private:
    // Row of `id` in the unfiltered list, or -1.
    [[nodiscard]] int rowForID(int id) const;

    void applyFilter();

    // Re-selects `currentID_` after the filter changed, or clears the combo when the current
    // entry is no longer among the visible ones.
    void syncComboToCurrent();

    QStringList labels_;
    // id -> row. currentLabel() is read on every preview refresh, which is every keystroke in
    // the quick-rule form; a linear scan of six figures of ids there is felt.
    QHash<int, int> idToRow_;
    QList<int> ids_;
    int currentID_ = -1;

    QLineEdit* filter_ = nullptr;
    QComboBox* combo_ = nullptr;
    QStringListModel* model_ = nullptr;
    QSortFilterProxyModel* proxy_ = nullptr;
    QTimer* filterDebounce_ = nullptr;
};
