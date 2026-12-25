#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <limits>
#include "LoudnessMeter.h"
#include "SignalHelpers.h"

using namespace lufs;
using namespace testsig;
using Catch::Approx;

namespace {
LoudnessMeter prepared (double fs, int channels = 2)
{
    LoudnessMeter m;
    m.prepare (fs, channels);
    return m;
}
}

TEST_CASE("48k shelf coefficients match BS.1770")
{
    const auto c = detail::shelfCoefficients (48000.0);
    CHECK(c[0] == Approx( 1.53512485958697).margin(1e-9));
    CHECK(c[1] == Approx(-2.69169618940638).margin(1e-9));
    CHECK(c[2] == Approx( 1.19839281085285).margin(1e-9));
    CHECK(c[3] == Approx(-1.69065929318241).margin(1e-9));
    CHECK(c[4] == Approx( 0.73248077421585).margin(1e-9));
}

TEST_CASE("EBU 3341 case 1: -23 dBFS 20 s -> -23.0")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0);
    auto m = prepared (fs);
    feedSegments (m, fs, { { -23.0, 20.0 } });
    CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
}

TEST_CASE("EBU 3341 case 2: -33 dBFS 20 s -> -33.0")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0);
    auto m = prepared (fs);
    feedSegments (m, fs, { { -33.0, 20.0 } });
    CHECK(m.integratedLufs() == Approx(-33.0).margin(0.1));
}

TEST_CASE("EBU 3341 case 3: -36/10s, -23/60s, -36/10s -> -23.0")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0);
    auto m = prepared (fs);
    feedSegments (m, fs, { { -36.0, 10.0 }, { -23.0, 60.0 }, { -36.0, 10.0 } });
    CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
}

TEST_CASE("EBU 3341 case 4: -72/10s, -36/10s, -23/60s, -36/10s, -72/10s -> -23.0")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0);
    auto m = prepared (fs);
    feedSegments (m, fs, { { -72.0, 10.0 }, { -36.0, 10.0 }, { -23.0, 60.0 }, { -36.0, 10.0 }, { -72.0, 10.0 } });
    CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
}

TEST_CASE("EBU 3341 case 5: -26/20s, -20/20.1s, -26/20s -> -23.0")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0);
    auto m = prepared (fs);
    feedSegments (m, fs, { { -26.0, 20.0 }, { -20.0, 20.1 }, { -26.0, 20.0 } });
    CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
}

TEST_CASE("mono -23 dBFS sine reads -26.0")
{
    auto m = prepared (48000.0, 1);
    feed (m, sine (48000.0, 1000.0, -23.0, 20.0), 1);
    CHECK(m.integratedLufs() == Approx(-26.0).margin(0.1));
}

TEST_CASE("no reading before 400 ms")
{
    auto m = prepared (48000.0);
    feedSegments (m, 48000.0, { { -23.0, 0.39 } });
    CHECK(std::isnan (m.integratedLufs()));
}

TEST_CASE("digital silence never produces a reading")
{
    auto m = prepared (48000.0);
    feed (m, std::vector<float> (48000 * 30, 0.0f), 2);
    CHECK(std::isnan (m.integratedLufs()));
    CHECK(m.measuredSeconds() == Approx(30.0));
}

TEST_CASE("block size does not change the result")
{
    const auto signal = sine (48000.0, 1000.0, -23.0, 20.0);
    auto ref = prepared (48000.0);
    feed (ref, signal, 2, static_cast<int> (signal.size()));
    for (int blockSize : { 1, 480, 441, 8192 })
    {
        auto m = prepared (48000.0);
        feed (m, signal, 2, blockSize);
        CHECK(m.integratedLufs() == Approx(ref.integratedLufs()).margin(0.001));
    }
}

TEST_CASE("reset clears the measurement")
{
    auto m = prepared (48000.0);
    feedSegments (m, 48000.0, { { -23.0, 20.0 } });
    m.reset();
    CHECK(std::isnan (m.integratedLufs()));
    CHECK(m.measuredSeconds() == 0.0);
    feedSegments (m, 48000.0, { { -33.0, 20.0 } });
    CHECK(m.integratedLufs() == Approx(-33.0).margin(0.1));
}

TEST_CASE("prepare at a new sample rate resets and stays correct")
{
    auto m = prepared (44100.0);
    feedSegments (m, 44100.0, { { -23.0, 20.0 } });
    m.prepare (96000.0, 2);
    CHECK(std::isnan (m.integratedLufs()));
    feedSegments (m, 96000.0, { { -33.0, 20.0 } });
    CHECK(m.integratedLufs() == Approx(-33.0).margin(0.1));
}

TEST_CASE("three hours of audio does not drift")
{
    auto m = prepared (44100.0);
    const auto oneSecond = sine (44100.0, 1000.0, -23.0, 1.0);   // whole cycles: loops seamlessly
    for (int s = 0; s < 10800; ++s)
        feed (m, oneSecond, 2, 4096);
    CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
    CHECK(m.measuredSeconds() == Approx(10800.0));
}

TEST_CASE("extra channels beyond stereo are ignored, not read out of bounds")
{
    auto m = prepared (48000.0, 2);
    const auto s = sine (48000.0, 1000.0, -23.0, 5.0);
    const float* chans[2] = { s.data(), s.data() };
    m.process (chans, 3, static_cast<int> (s.size()));   // claims 3 channels; only 2 exist
    CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
}

TEST_CASE("the meter recovers after NaN or inf input")
{
    for (float bad : { std::nanf (""), std::numeric_limits<float>::infinity() })
    {
        auto m = prepared (48000.0);
        std::vector<float> poison (480, 0.0f);
        poison[100] = bad;
        feed (m, poison, 2);
        feedSegments (m, 48000.0, { { -23.0, 20.0 } });
        CHECK(m.integratedLufs() == Approx(-23.0).margin(0.1));
    }
}

// ---- K-weighting across the spectrum (expectations from the ITU-R BS.1770 48 kHz table, not from our code)

namespace {
/** Gain in dB of the BS.1770 K-weighting at freqHz, from the standard's literal 48 kHz coefficients. */
double ituKWeightingDb (double freqHz)
{
    const double w = 2.0 * 3.14159265358979323846 * freqHz / 48000.0;
    auto magnitude = [w] (double b0, double b1, double b2, double a1, double a2)
    {
        const double nr = b0 + b1 * std::cos (w) + b2 * std::cos (2 * w), ni = -(b1 * std::sin (w) + b2 * std::sin (2 * w));
        const double dr = 1.0 + a1 * std::cos (w) + a2 * std::cos (2 * w), di = -(a1 * std::sin (w) + a2 * std::sin (2 * w));
        return std::sqrt ((nr * nr + ni * ni) / (dr * dr + di * di));
    };
    const double shelf = magnitude (1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585);
    const double highPass = magnitude (1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621);
    return 20.0 * std::log10 (shelf * highPass);
}
}

TEST_CASE("48k high-pass coefficients match BS.1770")
{
    const auto c = detail::highPassCoefficients (48000.0);
    CHECK(c[0] == 1.0);
    CHECK(c[1] == -2.0);
    CHECK(c[2] == 1.0);
    CHECK(c[3] == Approx(-1.99004745483398).margin(1e-9));
    CHECK(c[4] == Approx( 0.99007225036621).margin(1e-9));
}

TEST_CASE("K-weighting is right away from 1 kHz, at every sample rate")
{
    const double fs = GENERATE(44100.0, 48000.0, 96000.0);
    const double freq = GENERATE(50.0, 100.0, 10000.0);
    // A stereo sine at -23 dBFS peak has a mean-square sum of -23 dB; K-weighting and the -0.691 offset do the rest.
    const double expected = -23.0 - 0.691 + ituKWeightingDb (freq);
    auto m = prepared (fs);
    feed (m, sine (fs, freq, -23.0, 20.0), 2);
    INFO("fs " << fs << " freq " << freq);
    CHECK(m.integratedLufs() == Approx(expected).margin(0.1));
}
