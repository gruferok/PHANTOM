#pragma once

#include <QFont>
#include <QObject>
#include <QPalette>

class ThemeManager : public QObject {
    Q_OBJECT
public:
    QString system_style_name = "";
    QPalette system_palette;     // snapshot of the OS palette, taken on first apply
    QFont system_font;           // snapshot of the OS font, taken alongside it
    QString current_theme = "0"; // int: 0:system 1+:builtin string: QStyleFactory

    void ApplyTheme(const QString &theme, bool force = false);

    // Family name of the bundled brand typeface, or empty when the resource is
    // missing. Registered on first call, so nothing loads for users who never
    // select the theme that wants it.
    static QString BrandFontFamily();
signals:
    void themeChanged(QString themeName);
};

extern ThemeManager *themeManager;
