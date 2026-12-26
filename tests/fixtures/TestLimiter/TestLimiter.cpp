#include "TestLimiter.h"

TestLimiterProcessor::TestLimiterProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (gain_ = new juce::AudioParameterFloat (
        juce::ParameterID { "gain", 1 }, "Gain", juce::NormalisableRange<float> (0.0f, 24.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (
            [] (float v, int) { return juce::String (v, 1); })));
    addParameter (mode_ = new juce::AudioParameterChoice (juce::ParameterID { "mode", 1 }, "Mode", { "A", "B", "C" }, 0));
    addParameter (match_ = new juce::AudioParameterBool (juce::ParameterID { "match", 1 }, "Match", false));
    prepareToPlay (48000.0, 512);
}

void TestLimiterProcessor::prepareToPlay (double, int)
{
    for (auto& d : delay_)
        d.assign ((size_t) kLatencySamples, 0.0f);
    delayPos_ = 0;
    setLatencySamples (kLatencySamples);
}

bool TestLimiterProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void TestLimiterProcessor::render (juce::AudioBuffer<float>& buffer, float inputGain, float outputGain) noexcept
{
    const int channels = juce::jmin (2, buffer.getNumChannels());
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        for (int c = 0; c < channels; ++c)
        {
            auto* data = buffer.getWritePointer (c);
            const float in = data[i];
            data[i] = juce::jlimit (-1.0f, 1.0f, delay_[c][(size_t) delayPos_] * inputGain) * outputGain;
            delay_[c][(size_t) delayPos_] = in;
        }
        delayPos_ = (delayPos_ + 1) % kLatencySamples;
    }
}

void TestLimiterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const float gain = juce::Decibels::decibelsToGain (gain_->get());
    render (buffer, gain, match_->get() ? 1.0f / (gain * gain) : 1.0f);
}

void TestLimiterProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    render (buffer, 1.0f, 1.0f);
}

void TestLimiterProcessor::getStateInformation (juce::MemoryBlock& data)
{
    juce::MemoryOutputStream out (data, false);
    for (auto* p : getParameters())
        out.writeFloat (p->getValue());
}

void TestLimiterProcessor::setStateInformation (const void* data, int size)
{
    juce::MemoryInputStream in (data, (size_t) size, false);
    for (auto* p : getParameters())
        if (! in.isExhausted())
            p->setValueNotifyingHost (in.readFloat());
}

#if ! LUFS_TEST_LIMITER_IN_TESTS
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TestLimiterProcessor();
}
#endif
