#include "LoudnessMeter.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace lufs {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kAbsoluteGateLufs = -70.0;
constexpr double kRelativeGateLu = -10.0;

double energyToLufs (double energy) noexcept { return -0.691 + 10.0 * std::log10 (energy); }
}

namespace detail {

// Analogue-prototype parameters that reproduce the BS.1770 48 kHz
// coefficients exactly and give the equivalent response at other rates.
std::array<double, 5> shelfCoefficients (double fs)
{
    constexpr double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
    const double k  = std::tan (kPi * f0 / fs);
    const double vh = std::pow (10.0, gainDb / 20.0);
    const double vb = std::pow (vh, 0.4996667741545416);
    const double a0 = 1.0 + k / q + k * k;
    return { (vh + vb * k / q + k * k) / a0,
             2.0 * (k * k - vh) / a0,
             (vh - vb * k / q + k * k) / a0,
             2.0 * (k * k - 1.0) / a0,
             (1.0 - k / q + k * k) / a0 };
}

std::array<double, 5> highPassCoefficients (double fs)
{
    constexpr double f0 = 38.13547087602444, q = 0.5003270373238773;
    const double k  = std::tan (kPi * f0 / fs);
    const double a0 = 1.0 + k / q + k * k;
    return { 1.0, -2.0, 1.0,
             2.0 * (k * k - 1.0) / a0,
             (1.0 - k / q + k * k) / a0 };
}

} // namespace detail

void LoudnessMeter::prepare (double sampleRate, int numChannels)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    numChannels_ = std::clamp (numChannels, 1, kMaxChannels);
    subBlockLength_ = std::max (1, static_cast<int> (std::lround (sampleRate_ / 10.0)));

    const auto shelf = detail::shelfCoefficients (sampleRate_);
    const auto hp = detail::highPassCoefficients (sampleRate_);
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        shelf_[static_cast<size_t> (ch)].set (shelf);
        highPass_[static_cast<size_t> (ch)].set (hp);
    }
    reset();
}

void LoudnessMeter::reset() noexcept
{
    for (auto& f : shelf_)    f.clear();
    for (auto& f : highPass_) f.clear();
    subBlockSum_ = 0.0;
    subBlockFill_ = 0;
    recentSums_.fill (0.0);
    recentIndex_ = 0;
    recentCount_ = 0;
    binCount_.fill (0);
    binEnergy_.fill (0.0);
    samplesMeasured_ = 0;
}

void LoudnessMeter::process (const float* const* channels, int numChannels, int numSamples) noexcept
{
    const int chans = std::min ({ numChannels, numChannels_, kMaxChannels });
    if (chans <= 0 || numSamples <= 0)
        return;

    int pos = 0;
    while (pos < numSamples)
    {
        const int n = std::min (numSamples - pos, subBlockLength_ - subBlockFill_);

        for (int ch = 0; ch < chans; ++ch)
        {
            auto& shelf = shelf_[static_cast<size_t> (ch)];
            auto& hp = highPass_[static_cast<size_t> (ch)];
            const float* in = channels[ch] + pos;
            double sum = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double y = hp.tick (shelf.tick (static_cast<double> (in[i])));
                sum += y * y;
            }
            subBlockSum_ += sum;
        }

        subBlockFill_ += n;
        pos += n;
        if (subBlockFill_ == subBlockLength_)
            finishSubBlock();
    }

    samplesMeasured_ += static_cast<std::uint64_t> (numSamples);
}

void LoudnessMeter::finishSubBlock() noexcept
{
    if (! std::isfinite (subBlockSum_))
    {
        // NaN or inf in the input would otherwise stay in the filters forever.
        for (auto& f : shelf_)    f.clear();
        for (auto& f : highPass_) f.clear();
    }

    recentSums_[static_cast<size_t> (recentIndex_)] = subBlockSum_;
    recentIndex_ = (recentIndex_ + 1) % kSubBlocks;
    recentCount_ = std::min (recentCount_ + 1, kSubBlocks);
    subBlockSum_ = 0.0;
    subBlockFill_ = 0;

    if (recentCount_ < kSubBlocks)
        return;

    double total = 0.0;
    for (double s : recentSums_) total += s;
    const double energy = total / (static_cast<double> (kSubBlocks) * subBlockLength_);
    if (! (energy > 0.0) || ! std::isfinite (energy))
        return;                                             // silence, or NaN/inf input

    const double loudness = energyToLufs (energy);
    if (loudness < kAbsoluteGateLufs)
        return;

    const int bin = std::clamp (static_cast<int> ((loudness - kBinFloorLufs) * 10.0), 0, kNumBins - 1);
    ++binCount_[static_cast<size_t> (bin)];
    binEnergy_[static_cast<size_t> (bin)] += energy;
}

float LoudnessMeter::integratedLufs() const noexcept
{
    std::uint64_t count = 0;
    double energy = 0.0;
    for (int i = 0; i < kNumBins; ++i)
    {
        count += binCount_[static_cast<size_t> (i)];
        energy += binEnergy_[static_cast<size_t> (i)];
    }
    if (count == 0)
        return std::numeric_limits<float>::quiet_NaN();

    const double threshold = energyToLufs (energy / static_cast<double> (count)) + kRelativeGateLu;
    // A bin is kept when its centre is at or above the relative threshold.
    const int firstBin = std::clamp (static_cast<int> (std::ceil ((threshold - kBinFloorLufs) * 10.0 - 0.5)), 0, kNumBins - 1);

    count = 0;
    energy = 0.0;
    for (int i = firstBin; i < kNumBins; ++i)
    {
        count += binCount_[static_cast<size_t> (i)];
        energy += binEnergy_[static_cast<size_t> (i)];
    }
    if (count == 0)
        return std::numeric_limits<float>::quiet_NaN();

    return static_cast<float> (energyToLufs (energy / static_cast<double> (count)));
}

double LoudnessMeter::measuredSeconds() const noexcept
{
    return static_cast<double> (samplesMeasured_) / sampleRate_;
}

} // namespace lufs
