find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(GroupTest
    GroupTest.cpp
    ../src/database/entities/GroupMembership.cpp
)
target_include_directories(GroupTest PRIVATE ${CMAKE_SOURCE_DIR})
set_target_properties(GroupTest PROPERTIES AUTOMOC ON)
target_link_libraries(GroupTest PRIVATE Qt6::Test Threads::Threads)
add_test(NAME GroupTest COMMAND GroupTest)

add_executable(ProfileTestMarkerTest
    ProfileTestMarkerTest.cpp
    ../src/database/entities/ProfileTestMarker.cpp
)
target_include_directories(ProfileTestMarkerTest PRIVATE ${CMAKE_SOURCE_DIR})
set_target_properties(ProfileTestMarkerTest PROPERTIES AUTOMOC ON)
target_link_libraries(ProfileTestMarkerTest PRIVATE Qt6::Test)
add_test(NAME ProfileTestMarkerTest COMMAND ProfileTestMarkerTest)

# v2: chain editor — the auto-pick's ordering rules. Plain C++ on purpose: the
# rules need no Qt, so this one builds and runs wherever a compiler does.
add_executable(ChainPickerTest
    ChainPickerTest.cpp
    ../src/testing/ChainPicker.cpp
)
target_include_directories(ChainPickerTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME ChainPickerTest COMMAND ChainPickerTest)

# v2: pipeline v2 — the speed floor must measure every direction it judges. Plain
# C++ for the same reason.
add_executable(SpeedFloorPlanTest
    SpeedFloorPlanTest.cpp
    ../src/testing/pipeline/SpeedFloorPlan.cpp
)
target_include_directories(SpeedFloorPlanTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME SpeedFloorPlanTest COMMAND SpeedFloorPlanTest)

# LAN sync: the wire format two applications share. Plain C++ on purpose — the
# Kotlin side is held to the same definition by its own test, and neither needs a
# framework to run.
add_executable(LanSyncProtocolTest
    LanSyncProtocolTest.cpp
    ../src/sync/LanSyncProtocol.cpp
)
target_include_directories(LanSyncProtocolTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME LanSyncProtocolTest COMMAND LanSyncProtocolTest)

# v2: the host/port split must survive IPv6 — V2-304 (DNS address), V2-305 (WARP
# endpoint), V2-306 (wg-quick Endpoint). Plain C++ for the same reason as the
# three above: the rule needs no Qt, and neither does the test that pins it.
add_executable(HostPortTest
    HostPortTest.cpp
)
target_include_directories(HostPortTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME HostPortTest COMMAND HostPortTest)
