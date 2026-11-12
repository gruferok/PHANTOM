#pragma once

#include <QDialog>
#include <memory>

class QComboBox;
class QLineEdit;
class QListWidget;
class QTableWidget;

namespace Configs {
    class SubIdentity;
    struct IdentityField;
}

// Editor for the per-subscription client personas: User-Agent, HWID, device
// headers, extra headers and query parameters.
//
// Every field is three-state - inherit the global setting, send nothing, or
// send a specific value - because an empty box cannot express the difference
// between "no such header" and "this header, empty", and panels that fingerprint
// clients treat those as different requests.
class DialogSubIdentities : public QDialog {
    Q_OBJECT

public:
    explicit DialogSubIdentities(QWidget* parent = nullptr);

private:
    struct FieldEditor {
        QComboBox* mode = nullptr;
        QLineEdit* value = nullptr;
    };

    void buildUi();
    void reloadList(int selectId = -1);
    void loadInto(const std::shared_ptr<Configs::SubIdentity>& identity);
    void commitCurrent();
    void addIdentity();
    void cloneIdentity();
    void removeIdentity();
    void generateHwid();

    FieldEditor makeField(const QString& inheritLabel);
    static void applyField(const FieldEditor& editor, const Configs::IdentityField& field);
    static Configs::IdentityField readField(const FieldEditor& editor);

    static void fillPairTable(QTableWidget* table, const QList<QPair<QString, QString>>& pairs);
    static QList<QPair<QString, QString>> readPairTable(const QTableWidget* table);

    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    FieldEditor userAgent_;
    FieldEditor hwid_;
    FieldEditor os_;
    FieldEditor osVersion_;
    FieldEditor model_;
    QComboBox* hwidShape_ = nullptr;
    QTableWidget* headers_ = nullptr;
    QTableWidget* params_ = nullptr;

    std::shared_ptr<Configs::SubIdentity> current_;
};
