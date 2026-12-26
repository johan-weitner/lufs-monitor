include(Catch)

add_executable(lufs_tests
    MeterColourTests.cpp
    LoudnessMeterTests.cpp
    TransportTrackerTests.cpp
    HistoryTests.cpp
    TargetSearchTests.cpp
    CaptureBufferTests.cpp)
target_link_libraries(lufs_tests PRIVATE lufs_core Catch2::Catch2WithMain)
catch_discover_tests(lufs_tests)

add_executable(lufs_plugin_tests
    ProcessorTests.cpp)
target_link_libraries(lufs_plugin_tests PRIVATE LufsMonitor Catch2::Catch2)
catch_discover_tests(lufs_plugin_tests)
