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

add_subdirectory(fixtures/TestLimiter)

# TestLimiter is used twice: compiled in, for tests that need no hosting, and
# as the built VST3 bundle, for tests that do.
add_executable(lufs_plugin_tests
    ProcessorTests.cpp
    HostingTests.cpp
    fixtures/TestLimiter/TestLimiter.cpp)
target_link_libraries(lufs_plugin_tests PRIVATE LufsMonitor Catch2::Catch2 "-framework CoreFoundation")
add_dependencies(lufs_plugin_tests TestLimiter_VST3)
target_compile_definitions(lufs_plugin_tests PRIVATE
    LUFS_TEST_LIMITER_IN_TESTS=1
    LUFS_TEST_LIMITER_VST3="$<GENEX_EVAL:$<TARGET_PROPERTY:TestLimiter_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
catch_discover_tests(lufs_plugin_tests)
