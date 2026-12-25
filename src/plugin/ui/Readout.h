#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

/** "-14.2"; "--.-" when there is no reading (NaN or infinite). */
juce::String formatLufs (float lufs);
/** "Δ -0.2 LU", "Δ +1.3 LU", "Δ 0.0 LU"; empty when there is no reading. */
juce::String formatDelta (float deltaLU);
/** Whole seconds as mm:ss; minutes keep counting past 59. */
juce::String formatTime (float seconds);

/** The large measured LUFS-I number with its deviation from target below. */
class Readout final : public juce::Component
{
public:
    void setValues (float integratedLufs, float deltaLU);
    void paint (juce::Graphics&) override;

private:
    juce::String lufsText_ { "--.-" }, deltaText_;
    float delta_ = std::numeric_limits<float>::quiet_NaN();
};
