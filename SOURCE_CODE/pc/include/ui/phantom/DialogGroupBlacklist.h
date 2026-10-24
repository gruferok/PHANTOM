#pragma once

// v2: subscription blacklist

#include <QDialog>
#include <memory>

class QLabel;
class QLineEdit;
class QTableWidget;

namespace Configs {
    class Group;
}

// The banned-server list of one subscription: what is on it, why, and where each
// entry came from - plus the two ways off it, one entry at a time or the lot.
//
// A plain QTableWidget on purpose: these lists run to hundreds of rows, not to
// the hundred and fifty thousand the profile table has to survive, so the lazy
// model that table needs would be machinery with nothing to carry.
class DialogGroupBlacklist : public QDialog {
    Q_OBJECT

public:
    explicit DialogGroupBlacklist(const std::shared_ptr<Configs::Group>& group, QWidget* parent = nullptr);

private:
    void buildUi();
    void reload();
    void applyFilter() const;
    void removeSelected();
    void clearAll();
    void createGroup();
    void copyAddresses() const;

    std::shared_ptr<Configs::Group> group_;
    QLineEdit* filter_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* count_ = nullptr;
};
