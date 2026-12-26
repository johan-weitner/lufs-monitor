#pragma once
#include <optional>
#include "PluginProcessor.h"
#include "ui/ArcMeter.h"
#include "ui/HistoryGraph.h"
#include "ui/LimiterStrip.h"
#include "ui/Readout.h"

/** Reads a typed target: accepts a decimal comma, a trailing "LUFS", a Unicode
    minus or dash, and a bare positive number (a target is always negative).
    The result is clamped to the target range; text that is not a number gives
    nothing, so the caller can leave the target unchanged. */
std::optional<float> parseTargetText (const juce::String& text);

class LufsMonitorEditor final : public juce::AudioProcessorEditor,
                                private juce::Timer
{
public:
    static constexpr int kWidth = 900, kHeight = 650 + LimiterStrip::kHeight;

    explicit LufsMonitorEditor (LufsMonitorProcessor&);
    ~LufsMonitorEditor() override;

    /** Pulls the latest values from the processor and repaints what changed. */
    void refresh();

    /** What the display currently says, for checks that do not need a screen. */
    bool showsMeasuring() const noexcept { return shownMeasuring_; }
    juce::String shownReadingText() const;

    LimiterStrip& strip() noexcept { return limiterStrip_; }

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
    LimiterStrip limiterStrip_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> targetAttachment_;

    static constexpr int kStaleTicks = 6;          // ~200 ms of timer ticks without an audio callback

    float shownTarget_ = 0.0f, shownLufs_ = 0.0f, shownSeconds_ = -1.0f;
    bool shownMeasuring_ = false;
    std::uint32_t lastBlockCounter_ = 0;
    int ticksSinceBlock_ = 0;
    bool firstRefresh_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LufsMonitorEditor)
};
