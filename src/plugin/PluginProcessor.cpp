#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>
#include <limits>

namespace {

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    auto attributes = juce::AudioParameterFloatAttributes()
        .withLabel ("LUFS")
        .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1); })
        .withValueFromStringFunction ([] (const juce::String& s) { return s.getFloatValue(); });

    return { std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { LufsMonitorProcessor::kTargetId, 1 },
        "Target",
        juce::NormalisableRange<float> (-30.0f, -6.0f, 0.1f),
        -14.0f,
        attributes) };
}

} // namespace

LufsMonitorProcessor::LufsMonitorProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "LufsMonitor", createLayout()),
      target_ (apvts.getRawParameterValue (kTargetId)),
      integrated_ (std::numeric_limits<float>::quiet_NaN())
{
    meter_.prepare (48000.0, 2);
}

float LufsMonitorProcessor::targetLufs() const noexcept      { return target_->load (std::memory_order_relaxed); }
float LufsMonitorProcessor::integratedLufs() const noexcept  { return integrated_.load (std::memory_order_relaxed); }
float LufsMonitorProcessor::measuredSeconds() const noexcept { return seconds_.load (std::memory_order_relaxed); }
bool  LufsMonitorProcessor::isMeasuring() const noexcept     { return measuring_.load (std::memory_order_relaxed); }
void  LufsMonitorProcessor::requestReset() noexcept          { resetRequested_.store (true, std::memory_order_relaxed); }
bool  LufsMonitorProcessor::isResetPending() const noexcept  { return resetRequested_.load (std::memory_order_relaxed); }
std::uint32_t LufsMonitorProcessor::blockCounter() const noexcept { return blockCounter_.load (std::memory_order_relaxed); }

void LufsMonitorProcessor::prepareToPlay (double sampleRate, int)
{
    meter_.prepare (sampleRate, juce::jmax (1, getTotalNumInputChannels()));
    historyInterval_ = juce::jmax (1, juce::roundToInt (sampleRate / 10.0));
    tracker_.forget();
    clearMeasurement();
    measuring_.store (false, std::memory_order_relaxed);
    publish();
}

bool LufsMonitorProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void LufsMonitorProcessor::clearMeasurement() noexcept
{
    meter_.reset();
    history_.clear();
    samplesSinceHistoryPoint_ = 0;
}

void LufsMonitorProcessor::publish() noexcept
{
    integrated_.store (meter_.integratedLufs(), std::memory_order_relaxed);
    seconds_.store (static_cast<float> (meter_.measuredSeconds()), std::memory_order_relaxed);
}

void LufsMonitorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // The buffer is only ever read: the plugin is a meter and must not change the audio.
    const juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();

    applyPendingReset();

    bool hasTransport = false, isPlaying = false;
    std::int64_t position = 0;
    if (auto* playHead = getPlayHead())
    {
        if (const auto info = playHead->getPosition())
        {
            if (const auto samples = info->getTimeInSamples())
            {
                hasTransport = true;
                position = *samples;
                isPlaying = info->getIsPlaying();
            }
        }
    }

    const auto action = tracker_.update (hasTransport, isPlaying, position, numSamples);
    if (action == lufs::TransportAction::ResetThenMeasure)
        clearMeasurement();

    const bool measure = action != lufs::TransportAction::Pause;
    if (measure && numSamples > 0)
    {
        const int channels = juce::jmin (buffer.getNumChannels(), getTotalNumInputChannels());
        meter_.process (buffer.getArrayOfReadPointers(), channels, numSamples);

        samplesSinceHistoryPoint_ += numSamples;
        if (samplesSinceHistoryPoint_ >= historyInterval_)
        {
            const float reading = meter_.integratedLufs();
            while (samplesSinceHistoryPoint_ >= historyInterval_)
            {
                samplesSinceHistoryPoint_ -= historyInterval_;
                if (! std::isnan (reading))
                    history_.push (reading);
            }
        }
    }

    measuring_.store (measure, std::memory_order_relaxed);
    publish();
    blockCounter_.fetch_add (1, std::memory_order_relaxed);
}

void LufsMonitorProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    AudioProcessor::processBlockBypassed (buffer, midi);

    // Bypassed audio is not measured, but the display must say so and Reset must still work.
    applyPendingReset();
    measuring_.store (false, std::memory_order_relaxed);
    publish();
    blockCounter_.fetch_add (1, std::memory_order_relaxed);
}

void LufsMonitorProcessor::applyPendingReset() noexcept
{
    if (resetRequested_.exchange (false, std::memory_order_relaxed))
    {
        clearMeasurement();
        tracker_.forget();
    }
}

juce::AudioProcessorEditor* LufsMonitorProcessor::createEditor()
{
    return new LufsMonitorEditor (*this);
}

void LufsMonitorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (const auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void LufsMonitorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;
    if (const auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LufsMonitorProcessor();
}
