#pragma once
#include <array>
#include <cstdint>

namespace lufs {

namespace detail {
/** K-weighting stage 1 (high shelf) for the given sample rate: {b0, b1, b2, a1, a2}. */
std::array<double, 5> shelfCoefficients (double sampleRate);
/** K-weighting stage 2 (high-pass): {b0, b1, b2, a1, a2}. */
std::array<double, 5> highPassCoefficients (double sampleRate);
}

/** Integrated loudness per ITU-R BS.1770-4 / EBU R128 (400 ms blocks, 100 ms
    step, absolute gate -70 LUFS, relative gate -10 LU).

    No dependencies beyond the standard library, fixed memory, so it can run
    in a real-time audio callback or offline over a recorded buffer. Not
    thread-safe: call everything from one thread. */
class LoudnessMeter
{
public:
    static constexpr int kMaxChannels = 2;

    /** Computes the filters for this sample rate and clears the measurement. */
    void prepare (double sampleRate, int numChannels);

    /** Clears the measurement and filter state; keeps the configuration. */
    void reset() noexcept;

    /** Feeds audio. Channels beyond kMaxChannels are ignored. Real-time safe. */
    void process (const float* const* channels, int numChannels, int numSamples) noexcept;

    /** Integrated loudness in LUFS, or NaN until a block has passed the absolute gate. */
    float integratedLufs() const noexcept;

    /** Seconds of audio fed since the last reset. */
    double measuredSeconds() const noexcept;

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;
        void set (const std::array<double, 5>& c) noexcept { b0 = c[0]; b1 = c[1]; b2 = c[2]; a1 = c[3]; a2 = c[4]; }
        void clear() noexcept { z1 = z2 = 0; }
        double tick (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    static constexpr int    kNumBins      = 1000;      // 0.1 LU steps
    static constexpr double kBinFloorLufs = -70.0;     // = the absolute gate
    static constexpr int    kSubBlocks    = 4;         // 4 x 100 ms = one gating block

    void finishSubBlock() noexcept;

    double sampleRate_ = 48000.0;
    int numChannels_ = 2;
    int subBlockLength_ = 4800;

    std::array<Biquad, kMaxChannels> shelf_ {}, highPass_ {};

    double subBlockSum_ = 0.0;
    int subBlockFill_ = 0;
    std::array<double, kSubBlocks> recentSums_ {};
    int recentIndex_ = 0;
    int recentCount_ = 0;

    std::array<std::uint64_t, kNumBins> binCount_ {};
    std::array<double, kNumBins> binEnergy_ {};

    std::uint64_t samplesMeasured_ = 0;
};

} // namespace lufs
