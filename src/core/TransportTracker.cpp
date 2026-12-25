#include "TransportTracker.h"

namespace lufs {

TransportAction TransportTracker::update (bool hasTransport, bool isPlaying,
                                          std::int64_t positionSamples, int numSamples) noexcept
{
    if (! hasTransport)
    {
        forget();
        return TransportAction::Measure;
    }

    if (! isPlaying)
    {
        wasPlaying_ = false;        // expectedPosition_ keeps where playback stopped
        return TransportAction::Pause;
    }

    auto action = TransportAction::Measure;
    if (hasExpected_)
    {
        const auto drift = positionSamples - expectedPosition_;
        if (drift > kToleranceSamples || drift < -kToleranceSamples)
            action = TransportAction::ResetThenMeasure;
    }

    wasPlaying_ = true;
    hasExpected_ = true;
    expectedPosition_ = positionSamples + numSamples;
    return action;
}

void TransportTracker::forget() noexcept
{
    wasPlaying_ = false;
    hasExpected_ = false;
    expectedPosition_ = 0;
}

} // namespace lufs
