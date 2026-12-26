juce_add_plugin(LufsMonitor
    PRODUCT_NAME "LUFS Monitor"
    COMPANY_NAME "Weitner"
    BUNDLE_ID com.weitner.lufsmonitor
    PLUGIN_MANUFACTURER_CODE Wtnr
    PLUGIN_CODE Lufm
    FORMATS VST3 AU
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    VST3_CATEGORIES Fx Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD TRUE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(LufsMonitor PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
    OfflineRenderer.cpp
    PluginSlot.cpp
    AutoGain.cpp
    ui/ArcMeter.cpp
    ui/HistoryGraph.cpp
    ui/HostedWindow.cpp
    ui/LimiterStrip.cpp
    ui/Readout.cpp)

target_include_directories(LufsMonitor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(LufsMonitor PUBLIC
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(LufsMonitor
    PUBLIC
        lufs_core
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
    PRIVATE
        juce::juce_recommended_warning_flags)
