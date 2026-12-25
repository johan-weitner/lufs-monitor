#pragma once
#include <cmath>
#include <vector>
#include <algorithm>
#include "LoudnessMeter.h"

namespace testsig {

inline std::vector<float> sine (double fs, double freqHz, double dbfsPeak, double seconds)
{
    const auto n = static_cast<size_t> (std::llround (fs * seconds));
    const double amp = std::pow (10.0, dbfsPeak / 20.0);
    const double w = 2.0 * 3.14159265358979323846 * freqHz / fs;
    std::vector<float> out (n);
    for (size_t i = 0; i < n; ++i)
        out[i] = static_cast<float> (amp * std::sin (w * static_cast<double> (i)));
    return out;
}

/** Feeds the same mono signal to every channel, in blocks of blockSize. */
inline void feed (lufs::LoudnessMeter& m, const std::vector<float>& mono, int channels, int blockSize = 512)
{
    for (size_t pos = 0; pos < mono.size(); pos += static_cast<size_t> (blockSize))
    {
        const int n = static_cast<int> (std::min (mono.size() - pos, static_cast<size_t> (blockSize)));
        const float* chans[2] = { mono.data() + pos, mono.data() + pos };
        m.process (chans, channels, n);
    }
}

/** A sequence of (dBFS, seconds) 1 kHz segments, fed in stereo. */
inline void feedSegments (lufs::LoudnessMeter& m, double fs,
                          std::initializer_list<std::pair<double, double>> segments, int blockSize = 512)
{
    for (auto [db, secs] : segments)
        feed (m, sine (fs, 1000.0, db, secs), 2, blockSize);
}

} // namespace testsig
