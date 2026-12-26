#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include "CaptureBuffer.h"
#include "KnownPlugins.h"
#include "OfflineRenderer.h"
#include "PluginSlot.h"
#include "Pump.h"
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

//==============================================================================
namespace {

const juce::File fixture() { return juce::File (LUFS_TEST_LIMITER_VST3); }
const auto stereo = juce::AudioChannelSet::stereo();
const auto mono = juce::AudioChannelSet::mono();

struct SlotRig : PluginSlot::Listener
{
    PluginSlot slot { *this };
    std::vector<int> latencies;
    juce::StringArray touched;
    juce::String error;

    void slotLatencyChanged (int samples) override               { latencies.push_back (samples); }
    void slotControlTouched (const juce::String& id) override    { touched.add (id); }

    bool load (juce::AudioChannelSet layout = stereo, const juce::MemoryBlock& state = {})
    {
        const auto found = slot.describe (fixture(), error);
        return ! found.isEmpty() && slot.load (found[0], layout, 48000.0, 512, state, error);
    }

    juce::AudioProcessorParameter& control (int index) { return *slot.controls()[index]; }

    /** Processes a constant-level buffer until the latency is flushed; returns the last sample. */
    float steadyOutput (float input, bool bypassed = false)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        for (int block = 0; block < 4; ++block)
        {
            for (int c = 0; c < 2; ++c)
                juce::FloatVectorOperations::fill (buffer.getWritePointer (c), input, 512);
            REQUIRE(slot.process (buffer, bypassed));
        }
        return buffer.getSample (1, 511);
    }
};
}

TEST_CASE("slot: describe finds TestLimiter in its bundle")
{
    SlotRig rig;
    const auto found = rig.slot.describe (fixture(), rig.error);
    REQUIRE(found.size() == 1);
    CHECK(found[0].name == "TestLimiter");
    CHECK(found[0].pluginFormatName == "VST3");
}

TEST_CASE("slot: describe of a missing file is empty with an error")
{
    SlotRig rig;
    CHECK(rig.slot.describe (juce::File ("/nonexistent/Gone.vst3"), rig.error).isEmpty());
    CHECK(rig.error.isNotEmpty());
}

TEST_CASE("slot: empty slot does not touch the buffer")
{
    SlotRig rig;
    juce::AudioBuffer<float> buffer (2, 64);
    buffer.clear();
    buffer.setSample (0, 3, 0.25f);
    CHECK_FALSE(rig.slot.process (buffer, false));
    CHECK(buffer.getSample (0, 3) == 0.25f);
    CHECK(rig.slot.latencySamples() == 0);
    CHECK(rig.slot.name().isEmpty());
    CHECK(rig.slot.controls().isEmpty());
}

TEST_CASE("slot: loaded plugin processes audio and reports latency")
{
    SlotRig rig;
    REQUIRE(rig.load());
    CHECK(rig.slot.latencySamples() == 64);
    REQUIRE(rig.latencies.size() == 1);
    CHECK(rig.latencies[0] == 64);
    rig.control (0).setValue (0.25f);
    CHECK(rig.steadyOutput (0.1f) == Approx (0.1995f).margin (0.001f));
}

TEST_CASE("slot: bypassed processing leaves the level unchanged but keeps the delay")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (0).setValue (1.0f);
    CHECK(rig.steadyOutput (0.1f, true) == Approx (0.1f));

    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();
    for (int i = 0; i < 4; ++i)
        rig.slot.process (buffer, true);
    buffer.clear();
    buffer.setSample (0, 0, 0.5f);
    rig.slot.process (buffer, true);
    CHECK(buffer.getSample (0, 0) == 0.0f);
    CHECK(buffer.getSample (0, 64) == Approx (0.5f));

    CHECK(rig.steadyOutput (0.01f) == Approx (0.1585f).margin (0.001f));   // back to +24 dB afterwards
}

TEST_CASE("slot: blocks larger than prepared are still processed whole")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (0).setValue (0.25f);
    juce::AudioBuffer<float> buffer (2, 2000);
    for (int c = 0; c < 2; ++c)
        juce::FloatVectorOperations::fill (buffer.getWritePointer (c), 0.1f, 2000);
    REQUIRE(rig.slot.process (buffer, false));
    for (int i : { 600, 1100, 1999 })
        CHECK(buffer.getSample (0, i) == Approx (0.1995f).margin (0.001f));
}

TEST_CASE("slot: refuses a plugin that cannot run in mono and keeps what was loaded")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (0).setValue (0.25f);
    CHECK_FALSE(rig.load (mono));
    CHECK(rig.error == "TestLimiter cannot run in mono");
    CHECK(rig.slot.isLoaded());
    CHECK(rig.steadyOutput (0.1f) == Approx (0.1995f).margin (0.001f));
}

TEST_CASE("slot: a layout change the plugin rejects passes audio through until it fits again")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (0).setValue (0.25f);
    rig.slot.prepare (mono, 48000.0, 512);
    CHECK_FALSE(rig.slot.canRun());
    CHECK(rig.slot.latencySamples() == 0);
    juce::AudioBuffer<float> buffer (1, 512);
    buffer.clear();
    CHECK_FALSE(rig.slot.process (buffer, false));
    rig.slot.prepare (stereo, 48000.0, 512);
    CHECK(rig.slot.canRun());
    CHECK(rig.slot.latencySamples() == 64);
    CHECK(rig.steadyOutput (0.1f) == Approx (0.1995f).margin (0.001f));
}

TEST_CASE("slot: state round trip restores parameter values")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (0).setValueNotifyingHost (0.5f);
    rig.control (1).setValueNotifyingHost (1.0f);
    rig.steadyOutput (0.0f);
    const auto state = rig.slot.saveState();
    rig.slot.unload();
    CHECK(rig.slot.saveState().isEmpty());
    REQUIRE(rig.load (stereo, state));
    CHECK(rig.control (0).getValue() == Approx (0.5f).margin (1e-4));
    CHECK(rig.control (1).getCurrentValueAsText() == "C");
}

TEST_CASE("slot: createCopy has the same settings and is independent")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (0).setValueNotifyingHost (0.5f);
    const auto copy = rig.slot.createCopy (48000.0, 512, rig.error);
    REQUIRE(copy != nullptr);
    auto* copied = PluginSlot::findControlIn (*copy, PluginSlot::controlId (rig.control (0)));
    REQUIRE(copied != nullptr);
    CHECK(copied->getValue() == Approx (0.5f).margin (1e-4));
    CHECK(copy->isNonRealtime());
    copied->setValue (0.9f);
    CHECK(rig.control (0).getValue() == Approx (0.5f).margin (1e-4));
}

TEST_CASE("slot: controls leave out the bypass switch and are found by id")
{
    SlotRig rig;
    REQUIRE(rig.load());
    juce::StringArray names;
    for (auto* c : rig.slot.controls())
        names.add (c->getName (64));
    CHECK(names == juce::StringArray { "Gain", "Mode", "Match" });
    CHECK(rig.slot.findControl (PluginSlot::controlId (rig.control (1))) == &rig.control (1));
    CHECK(rig.slot.findControl ("nope") == nullptr);
    CHECK(rig.slot.findControl ("") == nullptr);
}

TEST_CASE("slot: grabbing a knob reports which control it was")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.control (1).beginChangeGesture();
    rig.control (1).endChangeGesture();
    CHECK(testsig::pumpUntil ([&] { return rig.touched.size() == 1; }, 2000));
    CHECK(rig.touched[0] == PluginSlot::controlId (rig.control (1)));
}

TEST_CASE("slot: unload returns latency to zero and notifies")
{
    SlotRig rig;
    REQUIRE(rig.load());
    rig.slot.unload();
    CHECK_FALSE(rig.slot.isLoaded());
    CHECK(rig.slot.latencySamples() == 0);
    CHECK(rig.latencies.back() == 0);
}

TEST_CASE("slot: listBundles finds VST3s but never LUFS Monitor itself")
{
    for (const auto& f : PluginSlot::listBundles())
    {
        CHECK(f.hasFileExtension ("vst3"));
        CHECK(f.getFileName() != "LUFS Monitor.vst3");
    }
}

TEST_CASE("known plugins: Master Plan 2 and Limit Pro, by exact name")
{
    REQUIRE(findKnownPlugin ("Master Plan 2") != nullptr);
    CHECK(juce::String (findKnownPlugin ("Master Plan 2")->control) == "Loud");
    REQUIRE(findKnownPlugin ("Limit Pro") != nullptr);
    CHECK(juce::String (findKnownPlugin ("Limit Pro")->control) == "Gain");
    CHECK(findKnownPlugin ("Limit Go") == nullptr);
    CHECK(findKnownPlugin ("") == nullptr);
}
