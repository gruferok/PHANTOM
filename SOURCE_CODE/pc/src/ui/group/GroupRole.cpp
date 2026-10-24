#include "include/ui/group/GroupRole.h"

#include <QObject>
#include <QPainter>
#include <QPixmap>

namespace UI {
    QColor GroupRoleColour(const Configs::GroupRole role) {
        // The brand palette, so the badges belong to the theme rather than
        // arriving as a second colour scheme. All four read on a light and on a
        // dark background, which the tab bar can be either of.
        switch (role) {
            case Configs::GroupRole::Pool: return {0xff, 0x3d, 0x7f};       // accent
            case Configs::GroupRole::Alive: return {0x22, 0xc5, 0x5e};      // green
            case Configs::GroupRole::Quarantine: return {0xea, 0xb3, 0x08}; // amber
            case Configs::GroupRole::Chains: return {0x7a, 0x7a, 0x8a};     // muted
            case Configs::GroupRole::Ordinary: break;
        }
        return {};
    }

    QIcon GroupRoleBadge(const Configs::GroupRole role) {
        if (role == Configs::GroupRole::Ordinary) return {};

        // Cached: refresh_groups runs on every change to the profile list, and
        // repainting four pixmaps each time would be work for nothing.
        static QHash<int, QIcon> cache;
        const int key = static_cast<int>(role);
        if (const auto found = cache.constFind(key); found != cache.constEnd()) return found.value();

        // Drawn large and left to Qt to scale down: the tab bar takes its icon
        // size from the style, and a pixmap made at exactly that many pixels
        // turns to mush on a scaled display.
        constexpr int kSide = 40;
        QPixmap pixmap(kSide, kSide);
        pixmap.fill(Qt::transparent);
        {
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(Qt::NoPen);
            painter.setBrush(GroupRoleColour(role));
            painter.drawEllipse(8, 8, kSide - 16, kSide - 16);
        }

        const QIcon icon(pixmap);
        cache.insert(key, icon);
        return icon;
    }

    QString GroupRoleName(const Configs::GroupRole role) {
        switch (role) {
            case Configs::GroupRole::Pool: return QObject::tr("Pool");
            case Configs::GroupRole::Alive: return QObject::tr("Passed the plan");
            case Configs::GroupRole::Quarantine: return QObject::tr("Quarantine");
            case Configs::GroupRole::Chains: return QObject::tr("Chains through the reference");
            case Configs::GroupRole::Ordinary: break;
        }
        return {};
    }
} // namespace UI
