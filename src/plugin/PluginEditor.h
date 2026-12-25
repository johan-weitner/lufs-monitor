#pragma once
#include "PluginProcessor.h"

class LufsMonitorEditor final : public juce::AudioProcessorEditor
{
public:
    static constexpr int kWidth = 900, kHeight = 650;

    explicit LufsMonitorEditor (LufsMonitorProcessor&);
    void paint (juce::Graphics&) override;

private:
    LufsMonitorProcessor& processor_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LufsMonitorEditor)
};
