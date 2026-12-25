#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <cstring>
#include "PluginProcessor.h"
#include "SignalHelpers.h"

using Catch::Approx;

namespace {

const juce::ScopedJuceInitialiser_GUI juceInit;

struct FakePlayHead : juce::AudioPlayHead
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

struct Rig
{
    LufsMonitorProcessor proc;
    FakePlayHead head;
    double fs;
    int blockSize;
    juce::MidiBuffer midi;

    explicit Rig (double sampleRate = 48000.0, int block = 512, bool withPlayHead = true)
        : fs (sampleRate), blockSize (block)
    {
        if (withPlayHead) proc.setPlayHead (&head);
        proc.setPlayConfigDetails (2, 2, fs, blockSize);
        proc.prepareToPlay (fs, blockSize);
    }

    /** Runs a 1 kHz stereo sine through the processor, advancing the fake transport while it plays. */
    void run (double dbfs, double seconds)
    {
        const auto block = testsig::sine (fs, 1000.0, dbfs, 1.0);    // one second, loops seamlessly
        const auto total = static_cast<juce::int64> (std::llround (fs * seconds));
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::int64 done = 0;
        size_t phase = 0;
        while (done < total)
        {
            const int n = static_cast<int> (std::min<juce::int64> (blockSize, total - done));
            buffer.setSize (2, n, false, false, true);
            for (int i = 0; i < n; ++i)
            {
                const float v = block[phase];
                buffer.setSample (0, i, v);
                buffer.setSample (1, i, v);
                phase = (phase + 1) % block.size();
            }
            proc.processBlock (buffer, midi);
            if (head.playing) head.position += n;
            done += n;
        }
    }
};

} // namespace

TEST_CASE("output is bit-identical to input")
{
    Rig rig;
    juce::Random rng (42);
    juce::AudioBuffer<float> buffer (2, 512), copy;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
            buffer.setSample (ch, i, rng.nextFloat() * 2.0f - 1.0f);
    buffer.setSample (0, 7, 1.0e-39f);                       // a denormal must survive too
    copy.makeCopyOf (buffer);
    rig.proc.processBlock (buffer, rig.midi);
    for (int ch = 0; ch < 2; ++ch)
        CHECK(std::memcmp (buffer.getReadPointer (ch), copy.getReadPointer (ch), 512 * sizeof (float)) == 0);
}

TEST_CASE("target parameter range and default")
{
    LufsMonitorProcessor proc;
    const auto range = proc.apvts.getParameterRange ("target");
    CHECK(range.start == -30.0f);
    CHECK(range.end == -6.0f);
    CHECK(range.interval == Approx(0.1f));
    CHECK(proc.targetLufs() == Approx(-14.0f));
    auto* param = proc.apvts.getParameter ("target");
    REQUIRE(param != nullptr);
    CHECK(param->convertFrom0to1 (param->getDefaultValue()) == Approx(-14.0f));
    CHECK(param->isAutomatable());
}

TEST_CASE("state round-trips the target")
{
    juce::MemoryBlock state;
    {
        LufsMonitorProcessor a;
        auto* param = a.apvts.getParameter ("target");
        param->setValueNotifyingHost (param->convertTo0to1 (-9.5f));
        a.getStateInformation (state);
    }
    LufsMonitorProcessor b;
    b.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    CHECK(b.targetLufs() == Approx(-9.5f));
}

TEST_CASE("garbage state is ignored and leaves the default target")
{
    LufsMonitorProcessor proc;
    const char junk[] = "this is not plugin state";
    proc.setStateInformation (junk, sizeof (junk));
    proc.setStateInformation (nullptr, 0);
    CHECK(proc.targetLufs() == Approx(-14.0f));
}

TEST_CASE("measures a -23 LUFS sine while playing")
{
    Rig rig;
    rig.run (-23.0, 20.0);
    CHECK(rig.proc.integratedLufs() == Approx(-23.0f).margin(0.1));
    CHECK(rig.proc.isMeasuring());
    CHECK(rig.proc.measuredSeconds() == Approx(20.0f).margin(0.02));
}

TEST_CASE("stopped transport pauses and keeps the reading")
{
    Rig rig;
    rig.run (-23.0, 10.0);
    const float before = rig.proc.integratedLufs();
    rig.head.playing = false;
    rig.run (-3.0, 10.0);                                    // loud audio while stopped must not count
    CHECK_FALSE(rig.proc.isMeasuring());
    CHECK(rig.proc.integratedLufs() == before);
    CHECK(rig.proc.measuredSeconds() == Approx(10.0f).margin(0.02));
}

TEST_CASE("resuming from the stop position continues, a new position starts over")
{
    Rig rig;
    rig.run (-23.0, 10.0);
    rig.head.playing = false;
    rig.run (-23.0, 1.0);
    rig.head.playing = true;
    rig.run (-23.0, 5.0);
    CHECK(rig.proc.measuredSeconds() == Approx(15.0f).margin(0.02));

    rig.head.playing = false;
    rig.run (-23.0, 1.0);
    rig.head.position = 0;
    rig.head.playing = true;
    rig.run (-33.0, 5.0);
    CHECK(rig.proc.measuredSeconds() == Approx(5.0f).margin(0.02));
    CHECK(rig.proc.integratedLufs() == Approx(-33.0f).margin(0.1));
}

TEST_CASE("no playhead measures anyway")
{
    Rig rig (48000.0, 512, false);
    rig.run (-23.0, 10.0);
    CHECK(rig.proc.isMeasuring());
    CHECK(rig.proc.integratedLufs() == Approx(-23.0f).margin(0.1));
}

TEST_CASE("requestReset clears reading and history")
{
    Rig rig;
    rig.run (-23.0, 5.0);
    REQUIRE(rig.proc.history().size() > 0);
    rig.proc.requestReset();
    rig.head.playing = false;
    rig.run (-23.0, 0.1);                                    // reset is applied at the next block, even when stopped
    CHECK(std::isnan (rig.proc.integratedLufs()));
    CHECK(rig.proc.history().size() == 0);
    CHECK(rig.proc.measuredSeconds() == 0.0f);
}

TEST_CASE("silence leaves the reading NaN and history empty")
{
    Rig rig;
    juce::AudioBuffer<float> buffer (2, 512);
    for (int i = 0; i < 2000; ++i)
    {
        buffer.clear();
        rig.proc.processBlock (buffer, rig.midi);
        rig.head.position += 512;
    }
    CHECK(std::isnan (rig.proc.integratedLufs()));
    CHECK(rig.proc.history().size() == 0);
    CHECK(rig.proc.isMeasuring());
}

TEST_CASE("prepareToPlay at a new rate resets and measures correctly")
{
    Rig rig (44100.0);
    rig.run (-23.0, 10.0);
    rig.fs = 96000.0;
    rig.proc.setPlayConfigDetails (2, 2, 96000.0, 512);
    rig.proc.prepareToPlay (96000.0, 512);
    CHECK(std::isnan (rig.proc.integratedLufs()));
    CHECK(rig.proc.history().size() == 0);
    rig.run (-33.0, 10.0);
    CHECK(rig.proc.integratedLufs() == Approx(-33.0f).margin(0.1));
}

TEST_CASE("history gains one point per 100 ms and decimates past capacity")
{
    Rig rig (48000.0, 4096);
    rig.run (-23.0, 2.0);
    CHECK(rig.proc.history().size() >= 15);
    CHECK(rig.proc.history().size() <= 17);
    CHECK(rig.proc.history().at (0) == Approx(-23.0f).margin(0.2));
    rig.run (-23.0, 3700.0);
    CHECK(rig.proc.history().size() <= LufsMonitorProcessor::kHistoryCapacity);
    CHECK(rig.proc.history().stride() == 2);
    CHECK(rig.proc.measuredSeconds() == Approx(3702.0f).margin(0.5));
    CHECK(rig.proc.integratedLufs() == Approx(-23.0f).margin(0.1));
}

TEST_CASE("mono and stereo layouts are accepted, others rejected")
{
    LufsMonitorProcessor proc;
    using Set = juce::AudioChannelSet;
    auto layout = [] (Set in, Set out) { juce::AudioProcessor::BusesLayout l; l.inputBuses.add (in); l.outputBuses.add (out); return l; };
    CHECK(proc.checkBusesLayoutSupported (layout (Set::stereo(), Set::stereo())));
    CHECK(proc.checkBusesLayoutSupported (layout (Set::mono(), Set::mono())));
    CHECK_FALSE(proc.checkBusesLayoutSupported (layout (Set::mono(), Set::stereo())));
    CHECK_FALSE(proc.checkBusesLayoutSupported (layout (Set::create5point1(), Set::create5point1())));
}

TEST_CASE("a mono bus measures a mono signal")
{
    LufsMonitorProcessor proc;
    proc.setPlayConfigDetails (1, 1, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);
    const auto s = testsig::sine (48000.0, 1000.0, -23.0, 10.0);
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buffer (1, 480);
    for (size_t pos = 0; pos + 480 <= s.size(); pos += 480)
    {
        buffer.copyFrom (0, 0, s.data() + pos, 480);
        proc.processBlock (buffer, midi);
    }
    CHECK(proc.integratedLufs() == Approx(-26.0f).margin(0.1));
}

TEST_CASE("a NaN in the input does not poison the reading")
{
    Rig rig;
    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();
    buffer.setSample (0, 10, std::nanf (""));
    rig.proc.processBlock (buffer, rig.midi);
    rig.head.position += 512;
    rig.run (-23.0, 10.0);                                   // everything after the NaN must still be measured
    CHECK(rig.proc.integratedLufs() == Approx(-23.0f).margin(0.1));
}
