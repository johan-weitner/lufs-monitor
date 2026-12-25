#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

/** Maps a deviation in LU onto the meter scale: -8 -> 0, 0 -> 0.5, +8 -> 1,
    clamped. No reading (NaN) rests at the centre. */
float needlePosition (float deltaLU);

/** Arc scale from -8 to +8 LU around the target, green at the centre through
    yellow to red at both ends, with a needle at the current deviation. */
class ArcMeter final : public juce::Component
{
public:
    static constexpr float kRangeLU = 8.0f;

    void setDelta (float deltaLU);
    void paint (juce::Graphics&) override;

private:
    float delta_ = std::numeric_limits<float>::quiet_NaN();
};
