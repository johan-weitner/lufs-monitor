#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <cmath>
#include <thread>
#include <utility>
#include "AutoGain.h"
#include "CaptureBuffer.h"
#include "KnownPlugins.h"
#include "OfflineRenderer.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "PluginSlot.h"
#include "Pump.h"
#include "SignalHelpers.h"
#include "TransportTracker.h"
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
        prepareForRender (limiter, capture.sampleRate(), blockSize);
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

TEST_CASE("slot: preparing from another thread does not deadlock with the message thread")
{
    SlotRig rig;
    REQUIRE(rig.load());
    for (int i = 0; i < 20; ++i)
    {
        std::atomic<bool> done { false };
        std::thread host ([&] { rig.slot.prepare (stereo, 48000.0, 256); done = true; });
        rig.slot.setNonRealtime (false);        // wants the same lock
        REQUIRE(testsig::pumpUntil ([&] { return done.load(); }, 5000));
        host.join();
    }
    CHECK(rig.slot.canRun());
}

TEST_CASE("slot: loading while another thread prepares does not deadlock")
{
    SlotRig rig;
    const auto found = rig.slot.describe (fixture(), rig.error);
    REQUIRE(found.size() == 1);

    // The slot is empty when prepare() starts, and may be filled before it has the lock.
    std::atomic<bool> stop { false };
    std::atomic<int> running { 3 };
    std::vector<std::thread> hosts;
    for (int t = 0; t < 3; ++t)
        hosts.emplace_back ([&]
        {
            while (! stop)
                rig.slot.prepare (stereo, 48000.0, 256);
            --running;
        });
    for (int i = 0; i < 300; ++i)
    {
        CHECK(rig.slot.load (found[0], stereo, 48000.0, 512, {}, rig.error));
        rig.slot.unload();
        if (i % 10 == 0)
            testsig::pump (1);
    }
    stop = true;
    REQUIRE(testsig::pumpUntil ([&] { return running.load() == 0; }, 5000));
    for (auto& host : hosts)
        host.join();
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

//==============================================================================
namespace {

const juce::String dash = juce::String::fromUTF8 ("\xe2\x80\x94");
const juce::String minus = juce::String::fromUTF8 ("\xe2\x88\x92");
const juce::String ellipsis = juce::String::fromUTF8 ("\xe2\x80\xa6");

/** A slot with TestLimiter and an AutoGain, driven the way the processor does. */
struct AutoRig : SlotRig
{
    AutoGain autoGain { slot };
    TransportTracker tracker;
    std::int64_t position = 0;
    double fs = 48000.0;

    AutoRig()
    {
        REQUIRE(load());
        autoGain.prepare (fs, 2);
    }

    bool arm (int controlIndex = 0, float lo = 0.0f, float hi = 1.0f, float target = -14.0f, bool expectRising = false)
    {
        return autoGain.arm ({ PluginSlot::controlId (control (controlIndex)), lo, hi, target, expectRising, "hint?" });
    }

    AutoState state() const { return autoGain.snapshot().state; }

    void block (const juce::AudioBuffer<float>& in, bool playing, bool hasTransport = true)
    {
        const int n = in.getNumSamples();
        const auto action = tracker.update (hasTransport, playing, position, n);
        autoGain.audioBlock (in.getArrayOfReadPointers(), in.getNumChannels(), n, hasTransport, playing, action);
        if (playing)
            position += n;
    }

    void feed (double seconds, double dbfs, bool playing = true, bool hasTransport = true)
    {
        const auto second = testsig::sine (fs, 1000.0, dbfs, 1.0);
        juce::AudioBuffer<float> in (2, 480);
        const int blocks = (int) std::lround (seconds * 100.0);
        for (int b = 0; b < blocks; ++b)
        {
            for (int c = 0; c < 2; ++c)
                in.copyFrom (c, 0, second.data() + (b % 100) * 480, 480);
            block (in, playing, hasTransport);
            if (b % 500 == 0)
                testsig::pump (60);     // let the 20 Hz timer run
        }
    }

    void stop()
    {
        juce::AudioBuffer<float> silence (2, 480);
        silence.clear();
        block (silence, false);
    }

    bool waitFor (AutoState s, int timeoutMs = 20000)
    {
        return testsig::pumpUntil ([&] { return state() == s; }, timeoutMs);
    }

    juce::String status()
    {
        const auto snap = autoGain.snapshot();
        return AutoGain::statusText (snap, PluginSlot::valueText (control (0), snap.resultValue));
    }
};

AutoSnapshot inState (AutoState state, AutoFailure failure = AutoFailure::None)
{
    AutoSnapshot s;
    s.state = state;
    s.failure = failure;
    s.controlName = "Gain";
    s.controlHint = "is Gain Match on?";
    return s;
}
}

TEST_CASE("auto: status text matches the spec for every state")
{
    const auto text = [] (const AutoSnapshot& s, const char* value = "") { return AutoGain::statusText (s, value); };

    CHECK(text (inState (AutoState::Idle)) == "Play the song once, then stop.");
    CHECK(text (inState (AutoState::Armed)) == "Waiting for playback" + ellipsis);

    auto s = inState (AutoState::Capturing);
    s.capturedSeconds = 83.4;
    CHECK(text (s) == "Recording 1:23 " + dash + " stop to finish");

    s = inState (AutoState::Searching);
    s.tryNumber = 3;
    CHECK(text (s) == "Try 3 of 10");

    s = inState (AutoState::Done);
    s.resultLufs = -14.02f;
    CHECK(text (s, "+7.4 dB") == "Set to +7.4 dB " + dash + " predicted " + minus + "14.0 LUFS");

    s = inState (AutoState::OutOfRange);
    s.resultLufs = -15.2f;
    s.atRangeLimit = true;
    CHECK(text (s, "+18.0 dB") == "Closest: " + minus + "15.2 LUFS at +18.0 dB (range limit)");
    s.atRangeLimit = false;
    CHECK(text (s, "B") == "Closest: " + minus + "15.2 LUFS at B");

    const auto failed = [&] (AutoFailure f) { return text (inState (AutoState::Failed, f)); };
    CHECK(failed (AutoFailure::TooShort) == "Recording too short");
    CHECK(failed (AutoFailure::Silent) == "Recording is silent");
    CHECK(failed (AutoFailure::CopyFailed) == "Plugin could not be copied for the search");
    CHECK(failed (AutoFailure::SampleRateChanged) == "Sample rate changed " + dash + " record again");
    CHECK(failed (AutoFailure::OutOfMemory) == "Ran out of memory while recording");
    CHECK(failed (AutoFailure::NoEffect) == "Gain does not change the loudness " + dash + " is Gain Match on?");
    CHECK(failed (AutoFailure::Quieter) == "Gain makes the song quieter " + dash + " is Gain Match on?");

    auto unknown = inState (AutoState::Failed, AutoFailure::NoEffect);
    unknown.controlHint.clear();
    CHECK(text (unknown) == "Gain does not change the loudness");
}

TEST_CASE("auto: arm needs a plugin and a control it has")
{
    AutoRig rig;
    CHECK_FALSE(rig.autoGain.arm ({ "nope", 0.0f, 1.0f, -14.0f, false, {} }));
    const auto id = PluginSlot::controlId (rig.control (0));
    rig.slot.unload();
    CHECK_FALSE(rig.autoGain.arm ({ id, 0.0f, 1.0f, -14.0f, false, {} }));
    CHECK(rig.state() == AutoState::Idle);
}

TEST_CASE("auto: full run sets the control so the song lands on target")
{
    AutoRig rig;
    REQUIRE(rig.arm());
    CHECK(rig.state() == AutoState::Armed);
    rig.feed (0.5, -23.0, false);       // stopped: keeps waiting
    CHECK(rig.state() == AutoState::Armed);
    rig.feed (20.0, -23.0);
    testsig::pump (100);
    CHECK(rig.state() == AutoState::Capturing);
    CHECK(rig.autoGain.snapshot().capturedSeconds == Approx (20.0).margin (0.02));
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::Done));

    const auto snap = rig.autoGain.snapshot();
    CHECK(rig.control (0).getValue() == Approx (0.375).margin (0.006));
    CHECK(snap.resultValue == Approx (rig.control (0).getValue()).margin (1e-5));
    CHECK(snap.resultLufs == Approx (-14.0).margin (0.1));
    CHECK(snap.tryNumber <= 10);
    CHECK(rig.status().startsWith ("Set to "));

    // The prediction holds for a real pass through the live plugin.
    LoudnessMeter meter;
    meter.prepare (48000.0, 2);
    const auto second = testsig::sine (48000.0, 1000.0, -23.0, 1.0);
    juce::AudioBuffer<float> buffer (2, 480);
    for (int b = 0; b < 2000; ++b)
    {
        for (int c = 0; c < 2; ++c)
            buffer.copyFrom (c, 0, second.data() + (b % 100) * 480, 480);
        rig.slot.process (buffer, false);
        meter.process (buffer.getArrayOfReadPointers(), 2, 480);
    }
    CHECK(meter.integratedLufs() == Approx (snap.resultLufs).margin (0.1));
}

TEST_CASE("auto: unreachable target ends OutOfRange at the range limit")
{
    AutoRig rig;
    REQUIRE(rig.arm (0, 0.0f, 0.25f));
    rig.feed (10.0, -23.0);
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::OutOfRange));
    CHECK(rig.control (0).getValue() == Approx (0.25));
    CHECK(rig.autoGain.snapshot().resultLufs == Approx (-17.0).margin (0.1));
    CHECK(rig.status().endsWith ("(range limit)"));
}

TEST_CASE("auto: recording shorter than 3 s fails as too short")
{
    AutoRig rig;
    rig.control (0).setValue (0.2f);
    REQUIRE(rig.arm());
    rig.feed (2.5, -23.0);
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::Failed));
    CHECK(rig.autoGain.snapshot().failure == AutoFailure::TooShort);
    CHECK(rig.control (0).getValue() == Approx (0.2f));
}

TEST_CASE("auto: silent recording fails as silent")
{
    AutoRig rig;
    REQUIRE(rig.arm());
    rig.feed (5.0, -200.0);
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::Failed));
    CHECK(rig.autoGain.snapshot().failure == AutoFailure::Silent);
}

TEST_CASE("auto: a control that does nothing fails and is put back")
{
    AutoRig rig;
    rig.control (1).setValue (0.5f);
    REQUIRE(rig.arm (1));
    rig.feed (5.0, -23.0);
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::Failed));
    CHECK(rig.autoGain.snapshot().failure == AutoFailure::NoEffect);
    CHECK(rig.status() == "Mode does not change the loudness " + dash + " hint?");
    CHECK(rig.control (1).getValue() == Approx (0.5f));
}

TEST_CASE("auto: a control that falls is an error only when it should rise")
{
    // Match on: +g dB in, -2g dB out, so loudness goes from -23 down as Gain goes up.
    for (const bool expectRising : { true, false })
    {
        AutoRig rig;
        rig.control (2).setValueNotifyingHost (1.0f);
        rig.steadyOutput (0.0f);
        REQUIRE(rig.arm (0, 0.0f, 1.0f, -30.0f, expectRising));
        rig.feed (5.0, -23.0);
        rig.stop();
        REQUIRE(rig.waitFor (expectRising ? AutoState::Failed : AutoState::Done));
        if (expectRising)
        {
            CHECK(rig.autoGain.snapshot().failure == AutoFailure::Quieter);
            CHECK(rig.control (0).getValue() == Approx (0.0f));
        }
        else
        {
            CHECK(rig.control (0).getValue() == Approx (7.0f / 24.0f).margin (0.006));
        }
    }
}

TEST_CASE("auto: a range between two steps is refused before recording")
{
    AutoRig rig;
    rig.control (1).setValueNotifyingHost (0.5f);
    REQUIRE(rig.arm (1, 0.1f, 0.2f));           // Mode has 0, 0.5 and 1
    CHECK(rig.state() == AutoState::Failed);
    CHECK(rig.autoGain.snapshot().failure == AutoFailure::EmptyRange);
    CHECK(rig.status() == "Mode has no setting inside this range");
    CHECK(rig.control (1).getValue() == Approx (0.5f));
}

TEST_CASE("auto: a position jump ends the capture and starts the search")
{
    AutoRig rig;
    REQUIRE(rig.arm());
    rig.feed (10.0, -23.0);
    rig.position = 0;                   // loop restart
    rig.feed (1.0, -6.0);               // must not be part of the recording
    REQUIRE(rig.waitFor (AutoState::Done));
    CHECK(rig.control (0).getValue() == Approx (0.375).margin (0.006));
}

TEST_CASE("auto: without transport, capture starts on arm and ends on Finish")
{
    AutoRig rig;
    REQUIRE(rig.arm());
    rig.feed (5.0, -23.0, false, false);
    testsig::pump (100);
    CHECK(rig.state() == AutoState::Capturing);
    rig.autoGain.finishCapture();
    REQUIRE(rig.waitFor (AutoState::Done));
}

TEST_CASE("auto: cancel while searching restores the control and returns to Idle")
{
    AutoRig rig;
    rig.control (0).setValue (0.1f);
    REQUIRE(rig.arm());
    rig.feed (60.0, -23.0);
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::Searching));
    rig.autoGain.cancel();
    CHECK(rig.state() == AutoState::Idle);
    CHECK(rig.control (0).getValue() == Approx (0.1f).margin (1e-4));
    testsig::pump (150);
    CHECK(rig.state() == AutoState::Idle);
}

TEST_CASE("auto: unloading the plugin while searching is safe, again and again")
{
    for (int i = 0; i < 10; ++i)
    {
        AutoRig rig;
        REQUIRE(rig.arm());
        rig.feed (5.0, -23.0);
        rig.stop();
        testsig::pumpUntil ([&] { return rig.state() != AutoState::Capturing; }, 2000);
        rig.slot.unload();
        rig.autoGain.slotChanged();
        CHECK(rig.state() == AutoState::Idle);
        testsig::pump (10);
    }
}

TEST_CASE("auto: destroying it while capturing or searching is safe")
{
    for (const bool searching : { false, true })
    {
        AutoRig rig;
        REQUIRE(rig.arm());
        rig.feed (30.0, -23.0);
        if (searching)
        {
            rig.stop();
            REQUIRE(rig.waitFor (AutoState::Searching));
        }
    }
    SUCCEED();
}

TEST_CASE("auto: sample-rate change while capturing fails with the right reason")
{
    AutoRig rig;
    REQUIRE(rig.arm());
    rig.feed (5.0, -23.0);
    rig.autoGain.prepare (96000.0, 2);
    REQUIRE(rig.waitFor (AutoState::Failed));
    CHECK(rig.autoGain.snapshot().failure == AutoFailure::SampleRateChanged);
}

TEST_CASE("auto: re-preparing at the same rate does not disturb a capture")
{
    AutoRig rig;
    REQUIRE(rig.arm());
    rig.feed (5.0, -23.0);
    rig.autoGain.prepare (48000.0, 2);
    rig.stop();
    REQUIRE(rig.waitFor (AutoState::Done));
}

//==============================================================================
namespace {

struct PlayHead : juce::AudioPlayHead
{
    bool playing = true;
    juce::int64 position = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setIsPlaying (playing);
        info.setTimeInSamples (position);
        return info;
    }
};

struct ProcessorRig
{
    PlayHead head;
    LufsMonitorProcessor proc;
    juce::String error;
    juce::AudioBuffer<float> buffer { 2, 480 };

    ProcessorRig()
    {
        proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, 48000.0, 480);
        proc.prepareToPlay (48000.0, 480);
    }

    void load()
    {
        const auto found = proc.slot().describe (fixture(), error);
        REQUIRE(found.size() == 1);
        REQUIRE(proc.loadHosted (found[0], error));
    }

    juce::AudioProcessorParameter& control (int index) { return *proc.slot().controls()[index]; }
    juce::String idOf (int index)                      { return PluginSlot::controlId (control (index)); }

    /** Plays a sine; returns the output peak over the last block. */
    float play (double seconds, double dbfs, bool pump = false)
    {
        const auto second = testsig::sine (48000.0, 1000.0, dbfs, 1.0);
        juce::MidiBuffer midi;
        for (int b = 0; b < (int) (seconds * 100.0); ++b)
        {
            for (int c = 0; c < 2; ++c)
                buffer.copyFrom (c, 0, second.data() + (b % 100) * 480, 480);
            proc.processBlock (buffer, midi);
            if (head.playing)
                head.position += 480;
            if (pump && b % 500 == 0)
                testsig::pump (60);
        }
        return buffer.getMagnitude (0, 480);
    }

    juce::MemoryBlock state()
    {
        juce::MemoryBlock m;
        proc.getStateInformation (m);
        return m;
    }

    void setState (const juce::MemoryBlock& m) { proc.setStateInformation (m.getData(), (int) m.getSize()); }
};

std::unique_ptr<juce::XmlElement> toXml (const juce::MemoryBlock& m)
{
    return juce::AudioProcessor::getXmlFromBinary (m.getData(), (int) m.getSize());
}

/** A saved state whose plugin does not exist. */
juce::MemoryBlock goneState()
{
    ProcessorRig rig;
    rig.load();
    auto xml = toXml (rig.state());
    auto* plugin = xml->getChildByName ("HOSTED")->getChildByName ("PLUGIN");
    REQUIRE(plugin != nullptr);
    plugin->setAttribute ("file", "/nonexistent/Gone.vst3");
    plugin->setAttribute ("name", "Gone");
    juce::MemoryBlock m;
    juce::AudioProcessor::copyXmlToBinary (*xml, m);
    return m;
}
}

TEST_CASE("processor: hosted plugin is in the signal path and the meter reads its output")
{
    ProcessorRig rig;
    rig.load();
    rig.control (0).setValueNotifyingHost (0.25f);
    const float peak = rig.play (20.0, -23.0);
    CHECK(peak == Approx (std::pow (10.0, -17.0 / 20.0)).margin (0.002));
    CHECK(rig.proc.integratedLufs() == Approx (-17.0).margin (0.1));
}

TEST_CASE("processor: reports the hosted plugin's latency, and zero after removal")
{
    ProcessorRig rig;
    rig.load();
    CHECK(rig.proc.getLatencySamples() == 64);
    rig.proc.removeHosted();
    CHECK(rig.proc.getLatencySamples() == 0);
}

TEST_CASE("processor: bypass passes the level unchanged but delayed")
{
    ProcessorRig rig;
    rig.load();
    rig.control (0).setValueNotifyingHost (1.0f);
    juce::MidiBuffer midi;
    rig.buffer.clear();
    rig.proc.processBlockBypassed (rig.buffer, midi);
    rig.buffer.clear();
    rig.buffer.setSample (0, 0, 0.5f);
    rig.proc.processBlockBypassed (rig.buffer, midi);
    CHECK(rig.buffer.getSample (0, 64) == Approx (0.5f));
    CHECK_FALSE(rig.proc.isMeasuring());
}

TEST_CASE("processor: state round trip restores plugin, its settings, control and range")
{
    juce::MemoryBlock saved;
    juce::String gainId;
    {
        ProcessorRig rig;
        rig.load();
        gainId = rig.idOf (0);
        rig.control (0).setValueNotifyingHost (0.5f);
        rig.play (0.1, -23.0);
        rig.proc.setControlId (gainId);
        rig.proc.setControlRange ({ 0.1f, 0.6f });
        saved = rig.state();
    }
    ProcessorRig rig;
    rig.setState (saved);
    REQUIRE(rig.proc.slot().name() == "TestLimiter");
    CHECK(rig.control (0).getValue() == Approx (0.5f).margin (1e-4));
    CHECK(rig.proc.controlId() == gainId);
    CHECK(rig.proc.controlRange().getStart() == Approx (0.1f));
    CHECK(rig.proc.controlRange().getEnd() == Approx (0.6f));
    CHECK_FALSE(rig.proc.learning());
    CHECK(rig.proc.getLatencySamples() == 64);
}

TEST_CASE("processor: v1 state loads with an empty slot and the saved target")
{
    juce::XmlElement v1 ("LufsMonitor");
    auto* param = v1.createNewChildElement ("PARAM");
    param->setAttribute ("id", "target");
    param->setAttribute ("value", -9.5);
    juce::MemoryBlock m;
    juce::AudioProcessor::copyXmlToBinary (v1, m);

    ProcessorRig rig;
    rig.load();                         // a leftover plugin must go
    rig.setState (m);
    CHECK(rig.proc.targetLufs() == Approx (-9.5f));
    CHECK_FALSE(rig.proc.slot().isLoaded());
    CHECK(rig.proc.missingPluginName().isEmpty());
}

TEST_CASE("processor: state without a plugin has no HOSTED element")
{
    ProcessorRig rig;
    CHECK(toXml (rig.state())->getChildByName ("HOSTED") == nullptr);
}

TEST_CASE("processor: missing plugin keeps and re-saves its saved state")
{
    const auto gone = goneState();
    ProcessorRig rig;
    rig.setState (gone);
    CHECK_FALSE(rig.proc.slot().isLoaded());
    CHECK(rig.proc.missingPluginName() == "Gone");
    CHECK(rig.play (0.1, -23.0) == Approx (std::pow (10.0, -23.0 / 20.0)).margin (1e-6));
    CHECK(toXml (rig.state())->getChildByName ("HOSTED")->toString() == toXml (gone)->getChildByName ("HOSTED")->toString());

    rig.proc.removeHosted();
    CHECK(rig.proc.missingPluginName().isEmpty());
    CHECK(toXml (rig.state())->getChildByName ("HOSTED") == nullptr);
}

TEST_CASE("processor: startAuto runs end to end through processBlock")
{
    ProcessorRig rig;
    rig.load();
    CHECK_FALSE(rig.proc.startAuto());          // no control chosen
    rig.proc.setControlId (rig.idOf (0));
    REQUIRE(rig.proc.startAuto());
    rig.play (20.0, -23.0, true);
    rig.head.playing = false;
    rig.play (0.05, -200.0);
    REQUIRE(testsig::pumpUntil ([&] { return rig.proc.autoGain().snapshot().state == AutoState::Done; }, 20000));
    CHECK(rig.control (0).getValue() == Approx (0.375).margin (0.006));
}

TEST_CASE("processor: changing the control cancels a running Auto")
{
    ProcessorRig rig;
    rig.load();
    rig.proc.setControlId (rig.idOf (0));
    rig.proc.setControlRange ({ 0.2f, 0.4f });
    REQUIRE(rig.proc.startAuto());
    rig.proc.setControlId (rig.idOf (1));
    CHECK(rig.proc.autoGain().snapshot().state == AutoState::Idle);
    CHECK(rig.proc.controlRange() == juce::Range<float> (0.0f, 1.0f));
}

TEST_CASE("processor: moving a knob chooses the control once")
{
    ProcessorRig rig;
    rig.load();
    CHECK(rig.proc.controlId().isEmpty());
    CHECK(rig.proc.learning());

    const auto grab = [&] (int i) { rig.control (i).beginChangeGesture(); rig.control (i).endChangeGesture(); testsig::pump (50); };
    grab (0);
    CHECK(rig.proc.controlId() == rig.idOf (0));
    CHECK_FALSE(rig.proc.learning());
    grab (1);
    CHECK(rig.proc.controlId() == rig.idOf (0));
    rig.proc.setLearning (true);
    grab (1);
    CHECK(rig.proc.controlId() == rig.idOf (1));
}

TEST_CASE("processor: range is kept inside 0..1 and never empty")
{
    ProcessorRig rig;
    rig.proc.setControlRange ({ -1.0f, 2.0f });
    CHECK(rig.proc.controlRange() == juce::Range<float> (0.0f, 1.0f));
    rig.proc.setControlRange ({ 1.0f, 1.0f });
    CHECK(rig.proc.controlRange().getLength() > 0.0f);
    CHECK(rig.proc.controlRange().getEnd() <= 1.0f);
}

TEST_CASE("processor: state set from another thread loads the plugin on the message thread")
{
    juce::MemoryBlock saved;
    {
        ProcessorRig rig;
        rig.load();
        saved = rig.state();
    }
    ProcessorRig rig;
    std::thread ([&] { rig.setState (saved); }).join();
    CHECK_FALSE(rig.proc.slot().isLoaded());
    CHECK(toXml (rig.state())->getChildByName ("HOSTED") != nullptr);   // saving meanwhile loses nothing
    testsig::pump (50);
    CHECK(rig.proc.slot().isLoaded());

    {
        ProcessorRig shortLived;                // gone before the message arrives
        std::thread ([&] { shortLived.setState (saved); }).join();
    }
    testsig::pump (50);
}

TEST_CASE("processor: several states set before the message thread runs: the last one wins")
{
    ProcessorRig source;
    source.load();
    source.control (0).setValueNotifyingHost (0.25f);
    const auto first = source.state();
    source.control (0).setValueNotifyingHost (0.5f);
    const auto last = source.state();

    ProcessorRig rig;
    std::thread ([&] { rig.setState (first); rig.setState (last); }).join();
    testsig::pump (50);
    REQUIRE(rig.proc.slot().isLoaded());
    CHECK(rig.control (0).getValue() == Approx (0.5f));
}

TEST_CASE("processor: a state set while another is being restored is not lost")
{
    ProcessorRig source;
    source.load();
    source.control (0).setValueNotifyingHost (0.25f);
    const auto first = source.state();
    source.control (0).setValueNotifyingHost (0.5f);
    const auto last = source.state();

    ProcessorRig rig;
    bool sent = false;
    rig.proc.beforeSlotChange = [&]
    {
        if (! std::exchange (sent, true))
            std::thread ([&] { rig.setState (last); }).join();
    };
    rig.setState (first);
    REQUIRE(sent);
    testsig::pump (50);
    REQUIRE(rig.proc.slot().isLoaded());
    CHECK(rig.control (0).getValue() == Approx (0.5f));
}

TEST_CASE("processor: loading or removing by hand overrides a state still waiting")
{
    ProcessorRig source;
    source.load();
    source.control (0).setValueNotifyingHost (0.5f);
    const auto saved = source.state();

    ProcessorRig loaded;
    std::thread ([&] { loaded.setState (saved); }).join();
    loaded.load();
    testsig::pump (50);
    REQUIRE(loaded.proc.slot().isLoaded());
    CHECK(loaded.control (0).getValue() == Approx (0.0f));

    ProcessorRig removed;
    std::thread ([&] { removed.setState (saved); }).join();
    removed.proc.removeHosted();
    testsig::pump (50);
    CHECK_FALSE(removed.proc.slot().isLoaded());
}

TEST_CASE("processor: saving while an empty state waits does not bring the old plugin back")
{
    const auto empty = ProcessorRig().state();
    ProcessorRig rig;
    rig.load();
    std::thread ([&] { rig.setState (empty); }).join();
    CHECK(toXml (rig.state())->getChildByName ("HOSTED") == nullptr);
    testsig::pump (50);
    CHECK_FALSE(rig.proc.slot().isLoaded());
}

TEST_CASE("processor: saving from another thread while the plugin is replaced saves the new one")
{
    ProcessorRig rig;
    rig.load();
    rig.control (0).setValueNotifyingHost (0.5f);

    juce::MemoryBlock saved;
    std::atomic<bool> done { false };
    std::thread host ([&] { saved = rig.state(); done = true; });
    juce::Thread::sleep (100);                  // the host is now waiting for the message thread
    rig.load();                                 // a fresh plugin: Gain is 0
    REQUIRE(testsig::pumpUntil ([&] { return done.load(); }, 5000));
    host.join();

    ProcessorRig reopened;
    reopened.setState (saved);
    REQUIRE(reopened.proc.slot().isLoaded());
    CHECK(reopened.control (0).getValue() == Approx (0.0f));
}

TEST_CASE("processor: announces that the plugin is about to go")
{
    ProcessorRig rig;
    rig.load();
    juce::AudioPluginInstance* seen = nullptr;
    rig.proc.beforeSlotChange = [&] { seen = rig.proc.slot().instance(); };
    auto* const instance = rig.proc.slot().instance();
    rig.proc.removeHosted();
    CHECK(seen == instance);
    CHECK_FALSE(rig.proc.slot().isLoaded());
}

//==============================================================================
namespace {

struct EditorRig : ProcessorRig
{
    std::unique_ptr<juce::AudioProcessorEditor> base { proc.createEditor() };
    LufsMonitorEditor& editor = *dynamic_cast<LufsMonitorEditor*> (base.get());
    LimiterStrip& strip = editor.strip();

    void loadFromMenu()         { strip.chooseBundle (fixture()); editor.refresh(); }
    void chooseGain()           { strip.chooseControl (0); editor.refresh(); }
};

void saveSnapshot (LufsMonitorEditor& editor, const char* name)
{
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("LUFS_SNAPSHOT_DIR", {}); dir.isNotEmpty())
    {
        const auto file = juce::File (dir).getChildFile (juce::String (name) + ".png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (editor.createComponentSnapshot (editor.getLocalBounds()), out);
    }
}
}

TEST_CASE("strip: empty slot shows only a hint and a disabled Auto")
{
    EditorRig rig;
    CHECK(rig.strip.shownPluginName().isEmpty());
    CHECK(rig.strip.shownStatus() == "Load a limiter to set the loudness automatically.");
    CHECK_FALSE(rig.strip.autoEnabled());
    CHECK(rig.strip.autoButtonText() == "Auto");
    saveSnapshot (rig.editor, "strip-empty");
}

TEST_CASE("strip: choosing a bundle loads it and lists its controls")
{
    EditorRig rig;
    rig.loadFromMenu();
    CHECK(rig.strip.shownPluginName() == "TestLimiter");
    CHECK(rig.strip.controlNames() == juce::StringArray { "Gain", "Mode", "Match" });
    CHECK(rig.strip.shownControl().isEmpty());
    CHECK_FALSE(rig.strip.autoEnabled());
    CHECK(rig.strip.shownStatus() == "Choose a control, or move its knob in the plugin.");
}

TEST_CASE("strip: a bundle that cannot be opened says so and keeps the slot")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.strip.chooseBundle (juce::File ("/nonexistent/Gone.vst3"));
    rig.editor.refresh();
    CHECK(rig.strip.shownStatus() == "Gone could not be opened");
    CHECK(rig.strip.shownPluginName() == "TestLimiter");
}

TEST_CASE("strip: choosing a control enables Auto and shows the range in its units")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.chooseGain();
    CHECK(rig.strip.shownControl() == "Gain");
    CHECK(rig.strip.autoEnabled());
    CHECK(rig.strip.rangeText() == "Search range  0.0 dB " + ellipsis + " 24.0 dB");
    CHECK(rig.strip.shownStatus() == "Play the song once, then stop.");
    saveSnapshot (rig.editor, "strip-loaded");
}

TEST_CASE("strip: moving a knob in the plugin shows up as the chosen control")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.control (2).beginChangeGesture();
    rig.control (2).endChangeGesture();
    testsig::pump (50);
    rig.editor.refresh();
    CHECK(rig.strip.shownControl() == "Match");
    CHECK(rig.strip.autoEnabled());
}

TEST_CASE("strip: Auto turns into Cancel and back")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.chooseGain();
    rig.strip.clickAuto();
    rig.editor.refresh();
    CHECK(rig.strip.autoButtonText() == "Cancel");
    CHECK(rig.strip.shownStatus() == "Waiting for playback" + ellipsis);
    rig.strip.clickAuto();
    rig.editor.refresh();
    CHECK(rig.strip.autoButtonText() == "Auto");
    CHECK(rig.strip.shownStatus() == "Play the song once, then stop.");
}

TEST_CASE("strip: Auto turns into Finish when the host has no transport")
{
    EditorRig rig;
    rig.proc.setPlayHead (nullptr);
    rig.loadFromMenu();
    rig.chooseGain();
    rig.strip.clickAuto();
    rig.play (5.0, -23.0, true);
    testsig::pump (100);
    rig.editor.refresh();
    CHECK(rig.strip.autoButtonText() == "Finish");
    rig.strip.clickAuto();
    CHECK(testsig::pumpUntil ([&] { return rig.proc.autoGain().snapshot().state == AutoState::Done; }, 20000));
    rig.editor.refresh();
    CHECK(rig.strip.shownStatus().startsWith ("Set to 9."));
    saveSnapshot (rig.editor, "strip-done");
}

TEST_CASE("strip: missing plugin is shown by name")
{
    const auto gone = goneState();
    EditorRig rig;
    rig.setState (gone);
    rig.editor.refresh();
    CHECK(rig.strip.shownPluginName() == "Missing: Gone");
    CHECK(rig.strip.shownStatus() == "Could not be loaded. Its settings are kept.");
    CHECK_FALSE(rig.strip.autoEnabled());
    rig.strip.clickRemove();
    rig.editor.refresh();
    CHECK(rig.strip.shownPluginName().isEmpty());
}

TEST_CASE("strip: Open shows the hosted window and Remove closes it")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.strip.clickOpen();
    CHECK(rig.strip.hostedWindowOpen());
    rig.strip.clickRemove();
    CHECK_FALSE(rig.strip.hostedWindowOpen());
    CHECK_FALSE(rig.proc.slot().isLoaded());
}

TEST_CASE("strip: hosted window closes before the plugin is swapped from outside")
{
    EditorRig rig;
    rig.loadFromMenu();
    const auto saved = rig.state();
    rig.strip.clickOpen();
    rig.setState (saved);           // e.g. undo or preset change in the host
    CHECK_FALSE(rig.strip.hostedWindowOpen());
    CHECK(rig.proc.slot().isLoaded());
}

TEST_CASE("editor: destroying it with the hosted window open is safe")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.strip.clickOpen();
    rig.base.reset();
    testsig::pump (50);
    rig.proc.removeHosted();        // must not call into the dead editor
    CHECK_FALSE(rig.proc.slot().isLoaded());
}

TEST_CASE("editor: during a search the big readout shows the latest try")
{
    EditorRig rig;
    rig.loadFromMenu();
    rig.chooseGain();
    rig.strip.clickAuto();
    rig.play (120.0, -23.0, true);
    rig.head.playing = false;
    rig.play (0.05, -200.0);
    const auto snap = [&] { return rig.proc.autoGain().snapshot(); };
    REQUIRE(testsig::pumpUntil ([&] { return snap().state == AutoState::Searching && ! std::isnan (snap().lastTryLufs); }, 10000));
    const auto before = snap();
    rig.editor.refresh();
    const auto after = snap();
    if (juce::exactlyEqual (before.lastTryLufs, after.lastTryLufs))     // no new try finished in between
        CHECK(rig.editor.shownReadingText() == formatLufs (after.lastTryLufs));
    CHECK(rig.strip.autoButtonText() == "Cancel");
    REQUIRE(testsig::pumpUntil ([&] { return snap().state == AutoState::Done; }, 30000));
    rig.editor.refresh();
    CHECK(rig.editor.shownReadingText() == formatLufs (rig.proc.integratedLufs()));
}

//==============================================================================
// Not part of a normal run: needs a real limiter.
//   LUFS_REAL_LIMITER="/Library/Audio/Plug-Ins/VST3/Limit Pro.vst3" lufs_plugin_tests "[real]"
TEST_CASE("real limiter: Auto lands on target and the next playback agrees", "[.][real]")
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("LUFS_REAL_LIMITER", {});
    REQUIRE(path.isNotEmpty());

    EditorRig rig;
    rig.strip.chooseBundle (juce::File (path));
    REQUIRE(rig.proc.slot().isLoaded());
    INFO(rig.strip.shownStatus());
    REQUIRE(rig.strip.shownControl().isNotEmpty());        // a known plugin: chosen automatically
    rig.strip.clickOpen();
    testsig::pump (1500);
    CHECK(rig.strip.hostedWindowOpen());

    // Drums, a pad and noise, with a quiet first half.
    constexpr int kSeconds = 40;
    juce::Random random (42);
    juce::AudioBuffer<float> song (2, kSeconds * 48000);
    float low[2] {};
    for (int i = 0; i < song.getNumSamples(); ++i)
    {
        const double t = i / 48000.0, beat = std::fmod (t, 0.5);
        const double section = t < kSeconds / 2 ? 0.5 : 1.0;
        const double kick = 0.5 * std::exp (-beat * 18) * std::sin (345.6 * beat);
        const double pad = 0.05 * (std::sin (1382.3 * t) + std::sin (2079.7 * t) + std::sin (2777.2 * t));
        const double hat = 0.12 * std::exp (-std::fmod (t, 0.25) * 50);
        for (int c = 0; c < 2; ++c)
        {
            const float noise = random.nextFloat() * 2 - 1;
            low[c] = 0.9f * low[c] + 0.1f * noise;
            song.setSample (c, i, (float) (section * (kick + pad + hat * noise + 0.12 * low[c])));
        }
    }

    juce::MidiBuffer midi;
    const auto playSong = [&]
    {
        rig.head.position = 0;
        rig.head.playing = true;
        for (int pos = 0; pos + 480 <= song.getNumSamples(); pos += 480)
        {
            for (int c = 0; c < 2; ++c)
                rig.buffer.copyFrom (c, 0, song, c, pos, 480);
            rig.proc.processBlock (rig.buffer, midi);
            rig.head.position += 480;
            if (pos % 240000 == 0)
                testsig::pump (60);
        }
        rig.head.playing = false;
        rig.buffer.clear();
        rig.proc.processBlock (rig.buffer, midi);
    };

    for (const float target : { -14.0f, -9.0f })
    {
        auto* param = rig.proc.apvts.getParameter (LufsMonitorProcessor::kTargetId);
        param->setValueNotifyingHost (param->convertTo0to1 (target));
        rig.strip.clickAuto();
        playSong();
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto snap = [&] { return rig.proc.autoGain().snapshot(); };
        int tries = 0;
        REQUIRE(testsig::pumpUntil ([&] { tries = juce::jmax (tries, snap().tryNumber); return ! snap().isBusy(); }, 40000));
        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        rig.editor.refresh();
        const auto status = rig.strip.shownStatus();
        REQUIRE(snap().state == AutoState::Done);
        CHECK(snap().resultLufs == Approx (target).margin (0.1));

        playSong();
        std::printf ("%s: target %.1f, \"%s\", next playback %.2f, %d tries, %.1f s\n", rig.strip.shownPluginName().toRawUTF8(),
                     target, status.toRawUTF8(), rig.proc.integratedLufs(), tries, ms / 1000.0);
        CHECK(rig.proc.integratedLufs() == Approx (snap().resultLufs).margin (0.2));
    }

    const auto id = rig.proc.controlId();
    const float value = rig.proc.slot().findControl (id)->getValue();
    const auto saved = rig.state();
    ProcessorRig reopened;
    reopened.setState (saved);
    REQUIRE(reopened.proc.slot().isLoaded());
    CHECK(reopened.proc.controlId() == id);
    CHECK(reopened.proc.slot().findControl (id)->getValue() == Approx (value).margin (1e-4));
}
