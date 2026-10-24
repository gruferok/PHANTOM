#pragma once

#include "include/database/GroupRoles.h"

#include <QColor>
#include <QIcon>
#include <QString>

namespace UI {
    [[nodiscard]] QColor GroupRoleColour(Configs::GroupRole role);

    // A small filled dot in the role's colour, for the group's tab. Null for
    // Ordinary: a badge on every tab would be decoration, and the point here is
    // that the groups the program made for itself stand out from the
    // subscriptions the user added.
    [[nodiscard]] QIcon GroupRoleBadge(Configs::GroupRole role);

    // Human-readable role, for tooltips.
    [[nodiscard]] QString GroupRoleName(Configs::GroupRole role);
} // namespace UI
