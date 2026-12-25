#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <limits>
#include <cstring>
#include "PluginProcessor.h"
#include "SignalHelpers.h"

using Catch::Approx;

// JUCE must be started and shut down inside main: as a static it would be torn
// down during static destruction, after parts of JUCE have already gone.
int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    return Catch::Session().run (argc, argv);
}

namespace {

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

// ---------------------------------------------------------------- editor

#include "PluginEditor.h"

TEST_CASE("formatLufs")
{
    CHECK(formatLufs (-14.23f) == "-14.2");
    CHECK(formatLufs (-9.0f) == "-9.0");
    CHECK(formatLufs (-0.04f) == "0.0");
    CHECK(formatLufs (std::nanf ("")) == "--.-");
    CHECK(formatLufs (std::numeric_limits<float>::infinity()) == "--.-");
    CHECK(formatLufs (-std::numeric_limits<float>::infinity()) == "--.-");
}

TEST_CASE("formatDelta")
{
    const auto d = juce::String::fromUTF8 ("\xce\x94");
    CHECK(formatDelta (-0.2f) == d + " -0.2 LU");
    CHECK(formatDelta (1.26f) == d + " +1.3 LU");
    CHECK(formatDelta (0.0f) == d + " 0.0 LU");
    CHECK(formatDelta (-0.04f) == d + " 0.0 LU");
    CHECK(formatDelta (0.04f) == d + " 0.0 LU");
    CHECK(formatDelta (-12.0f) == d + " -12.0 LU");
    CHECK(formatDelta (std::nanf ("")) == "");
}

TEST_CASE("formatTime")
{
    CHECK(formatTime (0.0f) == "00:00");
    CHECK(formatTime (84.3f) == "01:24");
    CHECK(formatTime (59.99f) == "00:59");
    CHECK(formatTime (3725.0f) == "62:05");
    CHECK(formatTime (-1.0f) == "00:00");
    CHECK(formatTime (std::nanf ("")) == "00:00");
}

TEST_CASE("needlePosition")
{
    CHECK(needlePosition (0.0f) == Approx(0.5f));
    CHECK(needlePosition (-8.0f) == Approx(0.0f));
    CHECK(needlePosition (8.0f) == Approx(1.0f));
    CHECK(needlePosition (4.0f) == Approx(0.75f));
    CHECK(needlePosition (-20.0f) == Approx(0.0f));
    CHECK(needlePosition (20.0f) == Approx(1.0f));
    CHECK(needlePosition (std::nanf ("")) == Approx(0.5f));
}

namespace {
void snapshot (LufsMonitorEditor& editor, const char* name)
{
    editor.refresh();
    const auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
    CHECK(image.getWidth() == 900);
    CHECK(image.getHeight() == 650);
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("LUFS_SNAPSHOT_DIR", {}); dir.isNotEmpty())
    {
        const auto file = juce::File (dir).getChildFile (juce::String (name) + ".png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        REQUIRE(out.openedOk());
        juce::PNGImageFormat().writeImageToStream (image, out);
    }
}

void setTarget (LufsMonitorProcessor& proc, float lufs)
{
    auto* param = proc.apvts.getParameter ("target");
    param->setValueNotifyingHost (param->convertTo0to1 (lufs));
}
}

TEST_CASE("editor constructs, paints and destroys headlessly")
{
    Rig rig;
    std::unique_ptr<juce::AudioProcessorEditor> base (rig.proc.createEditor());
    auto* editor = dynamic_cast<LufsMonitorEditor*> (base.get());
    REQUIRE(editor != nullptr);
    CHECK(editor->getWidth() == 900);
    CHECK(editor->getHeight() == 650);
    CHECK_FALSE(editor->isResizable());

    snapshot (*editor, "1-no-reading");

    rig.run (-14.2, 84.0);                       // on target
    snapshot (*editor, "2-on-target");

    setTarget (rig.proc, -11.5f);                // 2.7 LU under: yellow
    snapshot (*editor, "3-under");

    setTarget (rig.proc, -30.0f);                // far over: red, needle clamped
    rig.head.playing = false;
    rig.run (-14.2, 0.1);
    snapshot (*editor, "4-over-paused");
}

TEST_CASE("the reset button clears the measurement")
{
    Rig rig;
    rig.run (-23.0, 5.0);
    std::unique_ptr<juce::AudioProcessorEditor> editor (rig.proc.createEditor());
    juce::TextButton* reset = nullptr;
    for (auto* child : editor->getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*> (child); b != nullptr && b->getButtonText() == "Reset")
            reset = b;
    REQUIRE(reset != nullptr);
    reset->onClick();
    rig.run (-23.0, 0.01);
    CHECK(rig.proc.measuredSeconds() < 0.1f);
}

TEST_CASE("the plus and minus buttons step the target by 0.1 and stop at the limits")
{
    Rig rig;
    std::unique_ptr<juce::AudioProcessorEditor> editor (rig.proc.createEditor());
    auto find = [&] (const char* text)
    {
        juce::TextButton* found = nullptr;
        for (auto* child : editor->getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (child); b != nullptr && b->getButtonText() == text)
                found = b;
        return found;
    };
    auto* plus = find ("+");
    auto* minus = find ("-");
    REQUIRE(plus != nullptr);
    REQUIRE(minus != nullptr);

    plus->onClick();
    CHECK(rig.proc.targetLufs() == Approx(-13.9f).margin(0.001));
    minus->onClick();
    minus->onClick();
    CHECK(rig.proc.targetLufs() == Approx(-14.1f).margin(0.001));

    setTarget (rig.proc, -6.0f);
    plus->onClick();
    CHECK(rig.proc.targetLufs() == Approx(-6.0f));
    setTarget (rig.proc, -30.0f);
    minus->onClick();
    CHECK(rig.proc.targetLufs() == Approx(-30.0f));
}

// ---------------------------------------------------------------- review fixes

TEST_CASE("parseTargetText")
{
    auto ok = [] (const char* utf8, float expected)
    {
        const auto v = parseTargetText (juce::String::fromUTF8 (utf8));
        INFO(utf8);
        REQUIRE(v.has_value());
        CHECK(*v == Approx(expected).margin(0.0001));
    };
    ok ("-14.5", -14.5f);
    ok ("-14,5", -14.5f);                       // decimal comma
    ok ("-14.0 LUFS", -14.0f);
    ok (" -9 lufs ", -9.0f);
    ok ("14", -14.0f);                          // a target is always negative
    ok ("\xe2\x88\x92" "14", -14.0f);           // Unicode minus
    ok ("\xe2\x80\x93" "14,5", -14.5f);         // en dash
    ok ("-40", -30.0f);                         // clamped to the range
    ok ("-2", -6.0f);

    for (const char* bad : { "", "abc", "LUFS 14", "--14", "-14.5.2", "-", "1e3", "-14 dB" })
    {
        INFO(bad);
        CHECK_FALSE(parseTargetText (juce::String::fromUTF8 (bad)).has_value());
    }
}

TEST_CASE("bypassed processing shows paused and still honours Reset")
{
    Rig rig;
    rig.run (-23.0, 5.0);
    REQUIRE(rig.proc.isMeasuring());
    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();
    rig.proc.processBlockBypassed (buffer, rig.midi);
    CHECK_FALSE(rig.proc.isMeasuring());
    CHECK(rig.proc.integratedLufs() == Approx(-23.0f).margin(0.1));    // reading kept

    rig.proc.requestReset();
    rig.proc.processBlockBypassed (buffer, rig.midi);
    CHECK(std::isnan (rig.proc.integratedLufs()));
    CHECK(rig.proc.history().size() == 0);
}

TEST_CASE("the editor shows paused when the host stops calling process")
{
    Rig rig;
    std::unique_ptr<juce::AudioProcessorEditor> base (rig.proc.createEditor());
    auto* editor = dynamic_cast<LufsMonitorEditor*> (base.get());
    REQUIRE(editor != nullptr);
    rig.run (-23.0, 2.0);
    editor->refresh();
    CHECK(editor->showsMeasuring());
    for (int i = 0; i < 10; ++i)                // a third of a second of timer ticks with no audio callbacks
        editor->refresh();
    CHECK_FALSE(editor->showsMeasuring());
    rig.run (-23.0, 0.1);
    editor->refresh();
    CHECK(editor->showsMeasuring());
}

TEST_CASE("Reset shows a cleared display even while no audio is being processed")
{
    Rig rig;
    std::unique_ptr<juce::AudioProcessorEditor> base (rig.proc.createEditor());
    auto* editor = dynamic_cast<LufsMonitorEditor*> (base.get());
    REQUIRE(editor != nullptr);
    rig.run (-23.0, 5.0);
    editor->refresh();
    CHECK(editor->shownReadingText() == "-23.0");
    rig.proc.requestReset();                    // no processBlock follows
    editor->refresh();
    CHECK(editor->shownReadingText() == "--.-");
}
