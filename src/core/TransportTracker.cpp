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
        // After a stop, the host may resume from anywhere inside the last block it played.
        const auto earliest = (wasPlaying_ ? expectedPosition_ : lastBlockStart_) - kToleranceSamples;
        const auto latest = expectedPosition_ + kToleranceSamples;
        if (positionSamples < earliest || positionSamples > latest)
            action = TransportAction::ResetThenMeasure;
    }

    wasPlaying_ = true;
    hasExpected_ = true;
    lastBlockStart_ = positionSamples;
    expectedPosition_ = positionSamples + numSamples;
    return action;
}

void TransportTracker::forget() noexcept
{
    wasPlaying_ = false;
    hasExpected_ = false;
    expectedPosition_ = 0;
    lastBlockStart_ = 0;
}

} // namespace lufs
