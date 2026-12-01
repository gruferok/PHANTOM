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

# v2: V2-316 — the dashboard's bucket boundary is a floor, and SQLite's "/" truncates.
# This one needs a real SQLite, because the defect lives in SQL semantics rather than
# in the expression's shape: it uses the amalgamation already vendored for the app, so
# the test pins the engine the application ships. Costs one extra compile of sqlite3.c.
add_executable(TrafficStatsBucketTest
    TrafficStatsBucketTest.cpp
    ../3rdparty/SQLiteCpp/src/sqlite3.c
)
target_include_directories(TrafficStatsBucketTest PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/3rdparty/SQLiteCpp/include
)
add_test(NAME TrafficStatsBucketTest COMMAND TrafficStatsBucketTest)

# v2: V2-309 — a brace inside a JSON string is text, not structure. Plain C++ again,
# and instantiated for char16_t as well: that is the shape QString has, so the test
# covers the instantiation the application actually uses.
add_executable(JsonScanTest
    JsonScanTest.cpp
)
target_include_directories(JsonScanTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME JsonScanTest COMMAND JsonScanTest)

# A3-01 (rev/3.md): the service-check stage's survival rule — which driver
# outcomes reject a server and which survive as undecided. Plain C++ for the
# same reason as the two above.
add_executable(ServiceVerdictRuleTest
    ServiceVerdictRuleTest.cpp
    ../src/testing/pipeline/ServiceVerdictRule.cpp
)
target_include_directories(ServiceVerdictRuleTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME ServiceVerdictRuleTest COMMAND ServiceVerdictRuleTest)

# A3-02 (rev/3.md): local-calendar bucket arithmetic floors instead of
# truncating toward zero. The SQL itself is executed against real SQLite by
# tools/verify/db/bucket_expr_check.py, which compiles the same source.
add_executable(BucketExprTest
    BucketExprTest.cpp
    ../src/database/BucketExpr.cpp
)
target_include_directories(BucketExprTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME BucketExprTest COMMAND BucketExprTest)

# V-P01 — database transaction mutex serialises BEGIN…COMMIT/ROLLBACK.
add_executable(DatabaseTransactionTest
    DatabaseTransactionTest.cpp
)
target_include_directories(DatabaseTransactionTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME DatabaseTransactionTest COMMAND DatabaseTransactionTest)

# V-P02 — WAL checkpoint counter resets even on skipped/failed checkpoint.
add_executable(DatabaseCheckpointTest
    DatabaseCheckpointTest.cpp
)
target_include_directories(DatabaseCheckpointTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME DatabaseCheckpointTest COMMAND DatabaseCheckpointTest)

# V-P05 — guard before sub_clear: empty subscription does not wipe profiles.
add_executable(GroupUpdaterGuardTest
    GroupUpdaterGuardTest.cpp
)
target_include_directories(GroupUpdaterGuardTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME GroupUpdaterGuardTest COMMAND GroupUpdaterGuardTest)

# V-P09 — no system() in privilege-escalation paths (LinuxCap/MacOS).
add_executable(TestRunnerUiThreadTest
    TestRunnerUiThreadTest.cpp
)
target_include_directories(TestRunnerUiThreadTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME TestRunnerUiThreadTest COMMAND TestRunnerUiThreadTest)

# V-P10 — asset paths resolved from application dir, not CWD.
add_executable(GeoAssetValidateTest
    GeoAssetValidateTest.cpp
)
target_include_directories(GeoAssetValidateTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME GeoAssetValidateTest COMMAND GeoAssetValidateTest)

# V-P14 + general — worker pool reader/writer lock discipline.
add_executable(WorkerPoolTest
    WorkerPoolTest.cpp
)
target_include_directories(WorkerPoolTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME WorkerPoolTest COMMAND WorkerPoolTest)

# Direct regression — subscription guard order: parse before clear.
add_executable(UpdateVerifyTest
    UpdateVerifyTest.cpp
)
target_include_directories(UpdateVerifyTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME UpdateVerifyTest COMMAND UpdateVerifyTest)

add_executable(PortAllocatorTest
    PortAllocatorTest.cpp
    ../src/global/PortAllocator.cpp
)
target_include_directories(PortAllocatorTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME PortAllocatorTest COMMAND PortAllocatorTest)

add_executable(MarkerFilterTest
    MarkerFilterTest.cpp
    ../src/testing/MarkerFilter.cpp
)
target_include_directories(MarkerFilterTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME MarkerFilterTest COMMAND MarkerFilterTest)

add_executable(TestCheckpointTest
    TestCheckpointTest.cpp
    ../src/testing/pipeline/TestCheckpoint.cpp
    ../3rdparty/SQLiteCpp/src/sqlite3.c
)
target_include_directories(TestCheckpointTest PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/3rdparty/SQLiteCpp/include
)
add_test(NAME TestCheckpointTest COMMAND TestCheckpointTest)

add_executable(SchedulePolicyTest
    SchedulePolicyTest.cpp
    ../src/testing/SchedulePolicy.cpp
)
target_include_directories(SchedulePolicyTest PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME SchedulePolicyTest COMMAND SchedulePolicyTest)
