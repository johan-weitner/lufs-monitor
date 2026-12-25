#pragma once
#include <cstdint>

namespace lufs {

enum class TransportAction { Pause, Measure, ResetThenMeasure };

/** Decides, once per audio block, whether to measure, pause, or start a
    fresh measurement, from what the host says about its transport.

    Measures only while playing. Resuming from where playback stopped
    (anywhere inside the last block played) continues; starting anywhere else, or a jump during playback (loop,
    locate), starts over. With no transport information it always measures. */
class TransportTracker
{
public:
    /** positionSamples is the host timeline position of the block's first sample. */
    TransportAction update (bool hasTransport, bool isPlaying, std::int64_t positionSamples, int numSamples) noexcept;

    /** Drops any remembered position, so the next start is not compared with it. */
    void forget() noexcept;

private:
    static constexpr std::int64_t kToleranceSamples = 2;

    bool wasPlaying_ = false;
    bool hasExpected_ = false;
    std::int64_t expectedPosition_ = 0;   // where a continuing measurement would resume
    std::int64_t lastBlockStart_ = 0;     // hosts that stop mid-block park the cursor inside the last block
};

} // namespace lufs
