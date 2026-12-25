#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

/** Integrated loudness over the current pass, with a dashed line at the target. */
class HistoryGraph final : public juce::Component
{
public:
    static constexpr float kRangeLU = 8.0f;     // shows target +/- this

    explicit HistoryGraph (const LufsMonitorProcessor&);

    /** Repaints if the history or the target changed since the last call. */
    void refresh();
    /** Draws an empty graph while a reset is waiting for the audio thread. */
    void setCleared (bool shouldBeCleared);
    void paint (juce::Graphics&) override;

private:
    const LufsMonitorProcessor& processor_;
    int lastSize_ = -1;
    std::uint32_t lastGeneration_ = 0;
    float lastTarget_ = 0.0f;
    bool cleared_ = false;
};
