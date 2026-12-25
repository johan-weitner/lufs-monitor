#pragma once
#include "PluginProcessor.h"
#include "ui/ArcMeter.h"
#include "ui/HistoryGraph.h"
#include "ui/Readout.h"

class LufsMonitorEditor final : public juce::AudioProcessorEditor,
                                private juce::Timer
{
public:
    static constexpr int kWidth = 900, kHeight = 650;

    explicit LufsMonitorEditor (LufsMonitorProcessor&);
    ~LufsMonitorEditor() override;

    /** Pulls the latest values from the processor and repaints what changed. */
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class KnobLook;

    void timerCallback() override { refresh(); }
    void nudgeTarget (float deltaLufs);
    void commitTargetText();

    LufsMonitorProcessor& processor_;
    std::unique_ptr<KnobLook> knobLook_;

    juce::Slider targetKnob_;
    juce::Label targetField_;
    juce::TextButton minusButton_ { "-" }, plusButton_ { "+" }, resetButton_ { "Reset" };
    Readout readout_;
    ArcMeter arcMeter_;
    HistoryGraph historyGraph_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> targetAttachment_;

    float shownTarget_ = 0.0f, shownLufs_ = 0.0f, shownSeconds_ = -1.0f;
    bool shownMeasuring_ = false;
    bool firstRefresh_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LufsMonitorEditor)
};
