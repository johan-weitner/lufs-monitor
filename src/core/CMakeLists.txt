add_library(lufs_core STATIC
    MeterColour.cpp
    LoudnessMeter.cpp
    TransportTracker.cpp
    TargetSearch.cpp
    CaptureBuffer.cpp)
target_include_directories(lufs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(lufs_core PRIVATE -Wall -Wextra)
set_target_properties(lufs_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
