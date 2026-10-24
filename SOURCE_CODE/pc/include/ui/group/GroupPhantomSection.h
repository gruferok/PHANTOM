#pragma once

#include <QString>
#include <memory>

class QBoxLayout;
class QComboBox;
class QPushButton;
class QSpinBox;
class QTimeEdit;
class QWidget;

namespace Configs {
    class Group;
}

// The PHANTOM block of the group dialog: which server is trusted as the
// reference, which client persona fetches the subscription, and which test plan
// runs against it.
//
// Built in code and kept in its own file so the upstream dialog gains two lines
// rather than a rewrite - the group dialog is a file Throne still changes, and
// every line we add there is paid for again at the next merge.
class GroupPhantomSection {
public:
    // Inserts the block just above `beforeWidget` in `layout`.
    GroupPhantomSection(QWidget* parent, QBoxLayout* layout, QWidget* beforeWidget,
                        const std::shared_ptr<Configs::Group>& group);

    // Copies the chosen values back onto the group. Call from accept().
    void applyTo(const std::shared_ptr<Configs::Group>& group) const;

private:
    void fillReference(const std::shared_ptr<Configs::Group>& group) const;
    void fillIdentities(const std::shared_ptr<Configs::Group>& group) const;
    void fillPlans(const std::shared_ptr<Configs::Group>& group) const;

    // v2: per-subscription auto-update schedule. Builds the mode combo plus the
    // two value widgets, only one of which is visible at a time.
    void buildSchedule(QWidget* box, class QFormLayout* form, const std::shared_ptr<Configs::Group>& group);
    void syncScheduleWidgets() const;

    QComboBox* reference_ = nullptr;
    QComboBox* identity_ = nullptr;
    QComboBox* plan_ = nullptr;
    QSpinBox* recheck_ = nullptr;

    // v2: per-subscription auto-update schedule
    QComboBox* autoUpdateMode_ = nullptr;
    QSpinBox* autoUpdateMinutes_ = nullptr;
    QTimeEdit* autoUpdateAt_ = nullptr;

    // v2: subscription blacklist. Only created for a group that has a URL, so
    // applyTo and the sync helper have to tolerate a null.
    QPushButton* blacklist_ = nullptr;
};
