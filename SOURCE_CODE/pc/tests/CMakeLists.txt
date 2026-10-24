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
