#pragma once

namespace Configs {
    // The four verdict strings a service check can return. These cross the RPC
    // boundary to the core and back, so they are part of the contract with
    // core/server/test_utils/service_test_utils.go. Kept in a Qt-free header so
    // the survival rule (ServiceVerdictRule.h) and its test can use them without
    // pulling in the entity types.
    namespace Verdict {
        inline constexpr auto Ok = "ok";
        inline constexpr auto RegionBlocked = "region_blocked";
        inline constexpr auto Unreachable = "unreachable";
        inline constexpr auto Unknown = "unknown";
    } // namespace Verdict
} // namespace Configs
