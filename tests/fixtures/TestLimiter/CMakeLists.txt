# A real VST3 for the hosting tests. Built next to the tests, never installed.
juce_add_plugin(TestLimiter
    PRODUCT_NAME "TestLimiter"
    COMPANY_NAME "Weitner"
    BUNDLE_ID com.weitner.testlimiter
    PLUGIN_MANUFACTURER_CODE Wtnr
    PLUGIN_CODE Tlim
    FORMATS VST3
    IS_SYNTH FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(TestLimiter PRIVATE TestLimiter.cpp)
target_compile_definitions(TestLimiter PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(TestLimiter
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
