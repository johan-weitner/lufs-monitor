#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include "CaptureBuffer.h"
#include "OfflineRenderer.h"
#include "SignalHelpers.h"
#include "fixtures/TestLimiter/TestLimiter.h"

using Catch::Approx;
using namespace lufs;

namespace {

void fillWithSine (CaptureBuffer& capture, double fs, double dbfs, double seconds)
{
    const auto mono = testsig::sine (fs, 1000.0, dbfs, seconds);
    capture.configure (fs, 2, (std::int64_t) mono.size(), 48000);
    REQUIRE(capture.ensureHeadroom ((std::int64_t) mono.size()));
    const float* channels[] { mono.data(), mono.data() };
    REQUIRE(capture.write (channels, 2, (int) mono.size()) == (int) mono.size());
}

const auto never = [] { return false; };

struct RenderRig
{
    TestLimiterProcessor limiter;
    CaptureBuffer capture;

    explicit RenderRig (double dbfs, double seconds = 20.0) { fillWithSine (capture, 48000.0, dbfs, seconds); }

    RenderResult render (float gain, int blockSize = 512, std::function<bool()> cancel = never)
    {
        return renderLoudness (limiter, *limiter.getParameters()[0], gain, capture, blockSize, cancel);
    }
};
}

TEST_CASE("TestLimiter: unity gain delays by its latency and nothing else")
{
    TestLimiterProcessor p;
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 512; ++i)
        for (int c = 0; c < 2; ++c)
            buffer.setSample (c, i, (float) i / 1024.0f);
    p.processBlock (buffer, midi);
    for (int i = 0; i < 64; ++i)
        REQUIRE(buffer.getSample (0, i) == 0.0f);
    for (int i = 64; i < 512; ++i)
        REQUIRE(buffer.getSample (1, i) == (float) (i - 64) / 1024.0f);
}

TEST_CASE("renderLoudness: 0 dB gain reads the recording's own loudness")
{
    RenderRig rig (-23.0);
    const auto r = rig.render (0.0f);
    CHECK(r.lufs == Approx (-23.0).margin (0.1));
    CHECK_FALSE(r.cancelled);
}

TEST_CASE("renderLoudness: +6 dB gain reads 6 LU louder, the same every time")
{
    RenderRig rig (-23.0);
    const auto first = rig.render (0.25f);
    rig.render (1.0f);
    const auto second = rig.render (0.25f);
    CHECK(first.lufs == Approx (-17.0).margin (0.1));
    CHECK(first.lufs == second.lufs);
}

TEST_CASE("renderLoudness: hard clipping holds loudness below the unclipped value")
{
    RenderRig rig (-6.0);
    const auto r = rig.render (1.0f);
    CHECK(r.lufs < 18.0f);
    CHECK(r.lufs > -3.0f);
}

TEST_CASE("renderLoudness: silent capture returns NaN")
{
    RenderRig rig (-200.0, 5.0);
    CHECK(std::isnan (rig.render (0.5f).lufs));
}

TEST_CASE("renderLoudness: cancel returns promptly")
{
    RenderRig rig (-23.0);
    int calls = 0;
    const auto r = rig.render (0.0f, 512, [&] { return ++calls >= 3; });
    CHECK(r.cancelled);
    CHECK(calls < 10);
}

TEST_CASE("renderLoudness: block size does not matter")
{
    RenderRig rig (-23.0);
    CHECK(rig.render (0.25f, 480).lufs == Approx (rig.render (0.25f, 512).lufs).margin (0.01));
}

TEST_CASE("renderLoudness: latency is skipped, so exactly the recording is measured")
{
    // 0.4 s is one full gating block. If the 64 silent latency samples were measured
    // and the end dropped, the reading would be lower than an undelayed measurement.
    RenderRig rig (-23.0, 0.4);
    LoudnessMeter direct;
    direct.prepare (48000.0, 2);
    testsig::feed (direct, testsig::sine (48000.0, 1000.0, -23.0, 0.4), 2);
    CHECK(rig.render (0.0f).lufs == Approx (direct.integratedLufs()).margin (0.0001));
}
