include(Catch)

add_executable(lufs_tests
    MeterColourTests.cpp
    LoudnessMeterTests.cpp
    TransportTrackerTests.cpp
    HistoryTests.cpp)
target_link_libraries(lufs_tests PRIVATE lufs_core Catch2::Catch2WithMain)
catch_discover_tests(lufs_tests)
