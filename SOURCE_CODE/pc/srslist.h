#pragma once

// srslist.h — rule-set registry for sing-box rule-set resolution.
// Carried over into include/global/Configs.hpp; this file exists so a clean
// clone has the header that generate.cpp, RouteItem.cpp and
// dialog_manage_routes.cpp include (Q-09).
//
// Each entry is {rule-set tag, download URL}. The list is kept sorted by tag
// so generate.cpp's ruleSetUrl() can binary-search it.

#include <string_view>

namespace Configs {

inline const std::pair<std::string_view, std::string_view> ruleSetList[] = {
    {"throne-adblocksingbox", "https://raw.githubusercontent.com/217heidai/adblockfilters/main/rules/adblocksingbox.srs"},
};

inline constexpr std::size_t ruleSetListSize = sizeof(ruleSetList) / sizeof(ruleSetList[0]);

} // namespace Configs
