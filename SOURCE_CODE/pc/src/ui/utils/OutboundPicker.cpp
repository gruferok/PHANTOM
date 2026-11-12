#include "include/ui/utils/OutboundPicker.h"

#include "include/ui/utils/ComboBoxSizing.h"

#include <QComboBox>
#include <QLineEdit>
#include <QListView>
#include <QSortFilterProxyModel>
#include <QStringListModel>
#include <QTimer>
#include <QVBoxLayout>

namespace {
    // QSortFilterProxyModel's own filtering compiles a QRegularExpression and runs it over
    // every row on every keystroke. A plain substring test over six figures of rows is the
    // difference between a picker that types smoothly and one that stutters.
    class ContainsFilterProxy final : public QSortFilterProxyModel {
    public:
        using QSortFilterProxyModel::QSortFilterProxyModel;

        void setNeedle(const QString& needle) {
            if (needle_ == needle) return;
            needle_ = needle;
            invalidateRowsFilter();
        }

    protected:
        bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override {
            if (needle_.isEmpty()) return true;
            const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
            return idx.data(Qt::DisplayRole).toString().contains(needle_, Qt::CaseInsensitive);
        }

    private:
        QString needle_;
    };
} // namespace

OutboundPicker::OutboundPicker(QWidget* parent, const QList<QPair<QString, int>>& options)
    : QWidget(parent) {
    labels_.reserve(options.size());
    ids_.reserve(options.size());
    for (const auto& [label, id] : options) {
        if (!idToRow_.contains(id)) idToRow_.insert(id, static_cast<int>(labels_.size()));
        labels_ << label;
        ids_ << id;
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    filter_ = new QLineEdit(this);
    filter_->setClearButtonEnabled(true);
    filter_->setPlaceholderText(tr("Filter %1 outbounds...").arg(labels_.size()));
    layout->addWidget(filter_);

    combo_ = new QComboBox(this);
    ConstrainComboToContentsLength(combo_);
    // Any font, palette or style change makes QComboBox lay out every row of its drop-down
    // (QComboBox::changeEvent calls itemView()->doItemsLayout()), and simply moving this widget
    // into a tab is such a change. With per-row sizes that means shaping six figures of strings,
    // which measured four seconds on a real pool. Uniform sizes measure one row and derive the
    // rest. The view is created here, while the model is still empty, so that first layout is
    // over nothing.
    if (auto* listView = qobject_cast<QListView*>(combo_->view())) listView->setUniformItemSizes(true);
    model_ = new QStringListModel(labels_, this);
    proxy_ = new ContainsFilterProxy(this);
    proxy_->setSourceModel(model_);
    combo_->setModel(proxy_);
    combo_->setCurrentIndex(-1);
    // Never start blank: a caller that reads currentID() before the user touches anything
    // should get a real outbound rather than the -1 that happens to mean "proxy".
    if (!ids_.isEmpty()) setCurrentID(ids_.constFirst());
    layout->addWidget(combo_);

    // Typing narrows the list, but only once the user pauses: re-filtering runs over every
    // entry, and doing that per keystroke is what makes a picker feel stuck.
    filterDebounce_ = new QTimer(this);
    filterDebounce_->setSingleShot(true);
    filterDebounce_->setInterval(200);
    connect(filterDebounce_, &QTimer::timeout, this, &OutboundPicker::applyFilter);
    connect(filter_, &QLineEdit::textChanged, this, [this] { filterDebounce_->start(); });

    // activated(), not currentIndexChanged(): the latter also fires when the filter drops the
    // selected row, which would silently rewrite the rule the user is editing.
    connect(combo_, &QComboBox::activated, this, [this](int row) {
        if (row < 0) return;
        const int sourceRow = proxy_->mapToSource(proxy_->index(row, 0)).row();
        if (sourceRow < 0 || sourceRow >= ids_.size()) return;
        currentID_ = ids_[sourceRow];
        emit outboundChanged(currentID_);
    });
}

QString OutboundPicker::currentLabel() const {
    const int row = rowForID(currentID_);
    return row < 0 ? QString() : labels_[row];
}

int OutboundPicker::rowForID(int id) const {
    const auto it = idToRow_.constFind(id);
    return it == idToRow_.constEnd() ? -1 : it.value();
}

void OutboundPicker::setCurrentID(int id) {
    const int row = rowForID(id);
    if (row < 0) return;
    currentID_ = id;
    syncComboToCurrent();
}

void OutboundPicker::applyFilter() {
    static_cast<ContainsFilterProxy*>(proxy_)->setNeedle(filter_->text().trimmed());
    syncComboToCurrent();
}

void OutboundPicker::syncComboToCurrent() {
    const int row = rowForID(currentID_);
    if (row < 0) {
        combo_->setCurrentIndex(-1);
        return;
    }
    const QModelIndex mapped = proxy_->mapFromSource(model_->index(row, 0));
    // -1 leaves the box blank rather than showing a neighbour: the selection still stands,
    // it is only hidden by the filter, and displaying a different server would be a lie.
    combo_->setCurrentIndex(mapped.isValid() ? mapped.row() : -1);
}
