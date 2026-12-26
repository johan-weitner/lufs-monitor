#include "PluginProcessor.h"
#include "KnownPlugins.h"
#include "PluginEditor.h"
#include <cmath>
#include <limits>
#include <utility>

namespace {

constexpr const char* kHostedTag = "HOSTED";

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

LufsMonitorProcessor::~LufsMonitorProcessor() = default;

float LufsMonitorProcessor::targetLufs() const noexcept      { return target_->load (std::memory_order_relaxed); }
float LufsMonitorProcessor::integratedLufs() const noexcept  { return integrated_.load (std::memory_order_relaxed); }
float LufsMonitorProcessor::measuredSeconds() const noexcept { return seconds_.load (std::memory_order_relaxed); }
bool  LufsMonitorProcessor::isMeasuring() const noexcept     { return measuring_.load (std::memory_order_relaxed); }
void  LufsMonitorProcessor::requestReset() noexcept          { resetRequested_.store (true, std::memory_order_relaxed); }
bool  LufsMonitorProcessor::isResetPending() const noexcept  { return resetRequested_.load (std::memory_order_relaxed); }
std::uint32_t LufsMonitorProcessor::blockCounter() const noexcept { return blockCounter_.load (std::memory_order_relaxed); }

void LufsMonitorProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    slot_.prepare (getChannelLayoutOfBus (true, 0), sampleRate, samplesPerBlock);
    setLatencySamples (slot_.latencySamples());
    autoGain_.prepare (sampleRate, juce::jmax (1, getTotalNumInputChannels()));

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
    // Only the hosted plugin writes to the buffer. With an empty slot the audio is untouched.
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

    const int channels = juce::jmin (buffer.getNumChannels(), getTotalNumInputChannels());
    autoGain_.audioBlock (buffer.getArrayOfReadPointers(), channels, numSamples, hasTransport, isPlaying, action);
    slot_.process (buffer, false, getPlayHead());

    const bool measure = action != lufs::TransportAction::Pause;
    if (measure && numSamples > 0)
    {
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
    slot_.process (buffer, true, getPlayHead());        // keeps the reported latency true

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

void LufsMonitorProcessor::setNonRealtime (bool nonRealtime) noexcept
{
    AudioProcessor::setNonRealtime (nonRealtime);
    slot_.setNonRealtime (nonRealtime);
}

//==============================================================================
bool LufsMonitorProcessor::loadHosted (const juce::PluginDescription& description, juce::String& error)
{
    if (beforeSlotChange)
        beforeSlotChange();

    const double rate = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
    const int block = getBlockSize() > 0 ? getBlockSize() : 512;
    if (! slot_.load (description, getChannelLayoutOfBus (true, 0), rate, block, {}, error))
    {
        lastLoadError_ = error;
        return false;
    }

    autoGain_.slotChanged();
    lastLoadError_.clear();

    juce::String chosen;
    if (const auto* known = lufs::findKnownPlugin (slot_.name()))
        for (const auto* control : slot_.controls())
            if (control->getName (64) == known->control)
                chosen = lufs::PluginSlot::controlId (*control);

    {
        const juce::ScopedLock lock (stateLock_);
        hostedXml_.reset();
        restorePending_ = false;        // this choice is newer
        missingName_.clear();
        controlId_ = chosen;
        controlRange_ = { 0.0f, 1.0f };
    }
    learning_ = chosen.isEmpty();
    markSessionChanged();
    return true;
}

void LufsMonitorProcessor::removeHosted()
{
    if (beforeSlotChange)
        beforeSlotChange();

    autoGain_.slotChanged();
    slot_.unload();
    lastLoadError_.clear();
    learning_ = false;
    {
        const juce::ScopedLock lock (stateLock_);
        hostedXml_.reset();
        restorePending_ = false;        // this choice is newer
        missingName_.clear();
        controlId_.clear();
        controlRange_ = { 0.0f, 1.0f };
    }
    markSessionChanged();
}

juce::String LufsMonitorProcessor::missingPluginName() const
{
    const juce::ScopedLock lock (stateLock_);
    return missingName_;
}

juce::String LufsMonitorProcessor::controlId() const
{
    const juce::ScopedLock lock (stateLock_);
    return controlId_;
}

void LufsMonitorProcessor::setControlId (const juce::String& id)
{
    learning_ = false;
    if (id == controlId())
        return;

    autoGain_.cancel();
    {
        const juce::ScopedLock lock (stateLock_);
        controlId_ = id;
        controlRange_ = { 0.0f, 1.0f };
    }
    markSessionChanged();
}

juce::Range<float> LufsMonitorProcessor::controlRange() const
{
    const juce::ScopedLock lock (stateLock_);
    return controlRange_;
}

namespace {
juce::Range<float> validRange (juce::Range<float> range)
{
    constexpr float kNarrowest = 0.001f;
    const float lo = juce::jlimit (0.0f, 1.0f - kNarrowest, range.getStart());
    return { lo, juce::jlimit (lo + kNarrowest, 1.0f, range.getEnd()) };
}
}

void LufsMonitorProcessor::setControlRange (juce::Range<float> range)
{
    range = validRange (range);
    {
        const juce::ScopedLock lock (stateLock_);
        if (controlRange_ == range)
            return;
        controlRange_ = range;
    }
    markSessionChanged();
}

bool LufsMonitorProcessor::startAuto()
{
    const auto id = controlId();
    const auto range = controlRange();
    lufs::AutoRequest request { id, range.getStart(), range.getEnd(), targetLufs(), false, {} };

    const auto* control = slot_.findControl (id);
    const auto* known = lufs::findKnownPlugin (slot_.name());
    if (control != nullptr && known != nullptr && control->getName (64) == known->control)
    {
        request.expectRising = true;
        request.controlHint = known->hint;
    }
    return autoGain_.arm (request);
}

void LufsMonitorProcessor::slotLatencyChanged (int samples)
{
    setLatencySamples (samples);
}

void LufsMonitorProcessor::slotControlTouched (const juce::String& id)
{
    if (learning_)
        setControlId (id);
    markSessionChanged();       // the hosted plugin's settings are part of our state
}

void LufsMonitorProcessor::markSessionChanged()
{
    updateHostDisplay (ChangeDetails{}.withNonParameterStateChanged (true));
}

//==============================================================================
std::unique_ptr<juce::XmlElement> LufsMonitorProcessor::createHostedXml() const
{
    // State that is not in the slot is the current one, also when it is "no plugin".
    std::unique_ptr<juce::XmlElement> waiting;
    const auto isWaiting = [&]
    {
        const juce::ScopedLock lock (stateLock_);
        if (hostedXml_ != nullptr)
            waiting = std::make_unique<juce::XmlElement> (*hostedXml_);
        return hostedXml_ != nullptr || restorePending_;
    };

    if (isWaiting() || ! slot_.isLoaded())
        return waiting;

    // Holds off loading and removing until the snapshot is complete. Taken before
    // stateLock_, which the message thread may be waiting for. Then look again:
    // the slot may have changed while we waited.
    const juce::MessageManagerLock messageLock;
    if (isWaiting() || ! slot_.isLoaded())
        return waiting;

    const auto pluginState = slot_.saveState();
    const juce::ScopedLock lock (stateLock_);

    auto xml = std::make_unique<juce::XmlElement> (kHostedTag);
    xml->setAttribute ("controlId", controlId_);
    xml->setAttribute ("rangeLo", controlRange_.getStart());
    xml->setAttribute ("rangeHi", controlRange_.getEnd());
    xml->addChildElement (slot_.description().createXml().release());
    xml->createNewChildElement ("STATE")->addTextElement (pluginState.toBase64Encoding());
    return xml;
}

void LufsMonitorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (const auto xml = apvts.copyState().createXml())
    {
        if (auto hosted = createHostedXml())
            xml->addChildElement (hosted.release());
        copyXmlToBinary (*xml, destData);
    }
}

void LufsMonitorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;
    const auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    std::unique_ptr<juce::XmlElement> hosted;
    if (auto* child = xml->getChildByName (kHostedTag))
    {
        hosted = std::make_unique<juce::XmlElement> (*child);
        xml->removeChildElement (child, true);      // must not end up in the parameter tree
    }
    apvts.replaceState (juce::ValueTree::fromXml (*xml));

    {
        const juce::ScopedLock lock (stateLock_);
        hostedXml_ = std::move (hosted);
        restorePending_ = true;
        missingName_.clear();
    }

    // Plugins may only be created on the message thread.
    if (juce::MessageManager::existsAndIsCurrentThread())
        restoreHosted();
    else
        juce::MessageManager::callAsync ([this, alive = std::weak_ptr<bool> (alive_)]
                                         { if (! alive.expired()) restoreHosted(); });
}

void LufsMonitorProcessor::restoreHosted()
{
    std::unique_ptr<juce::XmlElement> xml;
    {
        const juce::ScopedLock lock (stateLock_);
        if (! std::exchange (restorePending_, false))
            return;     // already restored, or overridden by a manual choice
        if (hostedXml_ != nullptr)
            xml = std::make_unique<juce::XmlElement> (*hostedXml_);
    }

    if (beforeSlotChange)
        beforeSlotChange();
    autoGain_.slotChanged();
    lastLoadError_.clear();
    learning_ = false;

    juce::PluginDescription description;
    juce::MemoryBlock state;
    if (xml != nullptr)
    {
        for (const auto* child : xml->getChildIterator())
        {
            if (child->hasTagName ("STATE"))
                state.fromBase64Encoding (child->getAllSubText());
            else
                description.loadFromXml (*child);
        }
    }

    const double rate = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
    const int block = getBlockSize() > 0 ? getBlockSize() : 512;
    const bool loaded = xml != nullptr
                     && slot_.load (description, getChannelLayoutOfBus (true, 0), rate, block, state, lastLoadError_);
    if (! loaded)
        slot_.unload();

    const juce::ScopedLock lock (stateLock_);
    controlId_.clear();
    controlRange_ = { 0.0f, 1.0f };
    if (restorePending_)
        return;         // a newer state arrived meanwhile; its own restore follows
    if (loaded)
    {
        hostedXml_.reset();
        const auto id = xml->getStringAttribute ("controlId");
        if (slot_.findControl (id) != nullptr)
        {
            controlId_ = id;
            controlRange_ = validRange ({ (float) xml->getDoubleAttribute ("rangeLo", 0.0), (float) xml->getDoubleAttribute ("rangeHi", 1.0) });
        }
        learning_ = controlId_.isEmpty();
    }
    else if (xml != nullptr)
    {
        missingName_ = description.name.isNotEmpty() ? description.name : juce::String ("unknown plugin");
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LufsMonitorProcessor();
}
