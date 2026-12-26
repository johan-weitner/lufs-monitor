#pragma once
#include <vector>
#include <juce_audio_processors/juce_audio_processors.h>

/** Gain, then a hard clip at +-1, delayed by a fixed reported latency.
    Stereo only and without an editor, so the tests can check both.

    Parameters: 0 "gain" 0..24 dB; 1 "mode" A/B/C with no audible effect;
    2 "match" - divides the output by gain squared, so more gain is quieter. */
class TestLimiterProcessor final : public juce::AudioProcessor
{
public:
    static constexpr int kLatencySamples = 64;

    TestLimiterProcessor();

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    const juce::String getName() const override { return "TestLimiter"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

private:
    void render (juce::AudioBuffer<float>&, float inputGain, float outputGain) noexcept;

    juce::AudioParameterFloat* gain_;
    juce::AudioParameterChoice* mode_;
    juce::AudioParameterBool* match_;
    std::vector<float> delay_[2];
    int delayPos_ = 0;
};
