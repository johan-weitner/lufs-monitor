#include "PluginSlot.h"

namespace lufs {

PluginSlot::PluginSlot (Listener& listener) : listener_ (listener)
{
    formats_.addFormat (std::make_unique<juce::VST3PluginFormat>());
}

PluginSlot::~PluginSlot()
{
    cancelPendingUpdate();
    if (instance_ != nullptr)
        instance_->removeListener (this);
}

juce::Array<juce::File> PluginSlot::listBundles()
{
    juce::VST3PluginFormat format;
    juce::Array<juce::File> bundles;

    for (const auto& path : format.searchPathsForPlugins (format.getDefaultLocationsToSearch(), true, false))
        if (const juce::File file (path); file.getFileName() != "LUFS Monitor.vst3")
            bundles.addIfNotAlreadyThere (file);

    std::sort (bundles.begin(), bundles.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().compareNatural (b.getFileName()) < 0; });
    return bundles;
}

juce::Array<juce::PluginDescription> PluginSlot::describe (const juce::File& bundle, juce::String& error)
{
    juce::OwnedArray<juce::PluginDescription> found;
    if (bundle.exists())
        formats_.getFormat (0)->findAllTypesForFile (found, bundle.getFullPathName());

    juce::Array<juce::PluginDescription> result;
    for (const auto* d : found)
        result.add (*d);

    error = result.isEmpty() ? bundle.getFileNameWithoutExtension() + " could not be opened" : juce::String();
    return result;
}

bool PluginSlot::applyLayout (juce::AudioProcessor& p, const juce::AudioChannelSet& set)
{
    juce::AudioProcessor::BusesLayout layout;
    for (int i = 0; i < p.getBusCount (true); ++i)
        layout.inputBuses.add (i == 0 ? set : juce::AudioChannelSet::disabled());
    for (int i = 0; i < p.getBusCount (false); ++i)
        layout.outputBuses.add (i == 0 ? set : juce::AudioChannelSet::disabled());

    return p.setBusesLayout (layout)
        && p.getTotalNumInputChannels() == set.size()
        && p.getTotalNumOutputChannels() == set.size();
}

std::unique_ptr<juce::AudioPluginInstance> PluginSlot::create (const juce::PluginDescription& description,
                                                               const juce::AudioChannelSet& layout,
                                                               double sampleRate, int blockSize,
                                                               const juce::MemoryBlock& state, juce::String& error)
{
    auto created = formats_.createPluginInstance (description, sampleRate, blockSize, error);
    if (created == nullptr)
    {
        if (error.isEmpty())
            error = description.name + " could not be loaded";
        return nullptr;
    }

    if (! applyLayout (*created, layout))
    {
        error = description.name + " cannot run in " + (layout.size() == 1 ? "mono" : "stereo");
        return nullptr;
    }

    if (! state.isEmpty())
        created->setStateInformation (state.getData(), (int) state.getSize());

    error.clear();
    return created;
}

bool PluginSlot::load (const juce::PluginDescription& description, juce::AudioChannelSet layout,
                       double sampleRate, int blockSize, const juce::MemoryBlock& state, juce::String& error)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto created = create (description, layout, sampleRate, blockSize, state, error);
    if (created == nullptr)
        return false;

    created->setNonRealtime (nonRealtime_.load());
    created->prepareToPlay (sampleRate, blockSize);
    created->addListener (this);

    const juce::ScopedLock sl (structureLock_);
    layout_ = layout;
    description_ = description;
    swapIn (std::move (created), true, blockSize);
    return true;
}

void PluginSlot::unload()
{
    JUCE_ASSERT_MESSAGE_THREAD
    const juce::ScopedLock sl (structureLock_);
    description_ = {};
    swapIn (nullptr, false, 0);
}

void PluginSlot::swapIn (std::unique_ptr<juce::AudioPluginInstance> next, bool runnable, int blockSize)
{
    touchedParameter_.store (-1);
    {
        const juce::SpinLock::ScopedLockType pl (processLock_);
        std::swap (instance_, next);
        hasInstance_.store (instance_ != nullptr);
        preparedBlockSize_ = blockSize;
        runnable_.store (runnable, std::memory_order_release);
    }
    if (next != nullptr)        // the old one, destroyed outside the audio lock
    {
        next->removeListener (this);
        next->releaseResources();
        next.reset();
    }
    updateLatency();
}

juce::MemoryBlock PluginSlot::saveState() const
{
    juce::MemoryBlock state;
    if (instance_ != nullptr)
        instance_->getStateInformation (state);
    return state;
}

std::unique_ptr<juce::AudioPluginInstance> PluginSlot::createCopy (double sampleRate, int blockSize, juce::String& error)
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (! canRun())
        return nullptr;

    auto copy = create (description_, layout_, sampleRate, blockSize, saveState(), error);
    if (copy != nullptr)
    {
        copy->setNonRealtime (true);
        copy->prepareToPlay (sampleRate, blockSize);
    }
    return copy;
}

namespace {
bool isControl (const juce::AudioProcessor& owner, const juce::AudioProcessorParameter& p)
{
    return p.isAutomatable() && &p != owner.getBypassParameter() && ! p.getName (64).startsWith ("MIDI CC ");
}
}

juce::Array<juce::AudioProcessorParameter*> PluginSlot::controls() const
{
    juce::Array<juce::AudioProcessorParameter*> result;
    if (instance_ != nullptr)
        for (auto* p : instance_->getParameters())
            if (isControl (*instance_, *p))
                result.add (p);
    return result;
}

juce::String PluginSlot::controlId (const juce::AudioProcessorParameter& p)
{
    if (const auto* hosted = dynamic_cast<const juce::HostedAudioProcessorParameter*> (&p))
        return hosted->getParameterID();
    return juce::String (p.getParameterIndex());
}

juce::AudioProcessorParameter* PluginSlot::findControlIn (juce::AudioProcessor& processor, const juce::String& id)
{
    if (id.isNotEmpty())
        for (auto* p : processor.getParameters())
            if (controlId (*p) == id)
                return p;
    return nullptr;
}

juce::AudioProcessorParameter* PluginSlot::findControl (const juce::String& id) const
{
    return instance_ != nullptr ? findControlIn (*instance_, id) : nullptr;
}

juce::String PluginSlot::valueText (const juce::AudioProcessorParameter& p, float normalisedValue)
{
    const auto text = p.getText (normalisedValue, 32).trim();
    const auto unit = p.getLabel().trim();
    return unit.isEmpty() || text.endsWithIgnoreCase (unit) ? text : text + " " + unit;
}

void PluginSlot::prepare (juce::AudioChannelSet layout, double sampleRate, int blockSize)
{
    {
        const juce::ScopedLock sl (structureLock_);
        if (instance_ == nullptr)
        {
            updateLatency();
            return;
        }
    }

    // Preparing a hosted VST3 waits for the message thread. Take that lock before
    // ours, or a message-thread caller waiting for ours would deadlock with it.
    // The slot is looked at again below: it may have been emptied meanwhile.
    const juce::MessageManagerLock messageLock;
    const juce::ScopedLock sl (structureLock_);
    if (instance_ != nullptr)
    {
        {
            const juce::SpinLock::ScopedLockType pl (processLock_);
            runnable_.store (false, std::memory_order_release);     // process() stays out from here on
        }
        instance_->releaseResources();
        const bool fits = applyLayout (*instance_, layout);
        if (fits)
        {
            layout_ = layout;
            instance_->prepareToPlay (sampleRate, blockSize);
        }
        const juce::SpinLock::ScopedLockType pl (processLock_);
        preparedBlockSize_ = blockSize;
        runnable_.store (fits, std::memory_order_release);
    }
    updateLatency();
}

void PluginSlot::release()
{
    const juce::ScopedLock sl (structureLock_);
    if (instance_ != nullptr)
        instance_->releaseResources();
}

void PluginSlot::setNonRealtime (bool nonRealtime) noexcept
{
    nonRealtime_.store (nonRealtime);
    const juce::ScopedLock sl (structureLock_);
    if (instance_ != nullptr)
        instance_->setNonRealtime (nonRealtime);
}

bool PluginSlot::process (juce::AudioBuffer<float>& buffer, bool bypassed, juce::AudioPlayHead* playHead) noexcept
{
    // In an offline export there is time to wait for a swap; live there is not.
    const bool wait = nonRealtime_.load (std::memory_order_relaxed);
    if (wait)
        processLock_.enter();
    else if (! processLock_.tryEnter())
        return false;

    const bool run = runnable_.load (std::memory_order_acquire) && buffer.getNumSamples() > 0
                  && instance_ != nullptr && instance_->getTotalNumInputChannels() <= buffer.getNumChannels();
    if (run)
    {
        juce::MidiBuffer midi;
        instance_->setPlayHead (playHead);

        for (int start = 0; start < buffer.getNumSamples();)
        {
            const int n = juce::jmin (buffer.getNumSamples() - start, juce::jmax (1, preparedBlockSize_));
            juce::AudioBuffer<float> part (buffer.getArrayOfWritePointers(), instance_->getTotalNumInputChannels(), start, n);
            if (bypassed)
                instance_->processBlockBypassed (part, midi);
            else
                instance_->processBlock (part, midi);
            start += n;
        }
    }

    processLock_.exit();
    return run;
}

void PluginSlot::updateLatency()
{
    latency_.store (instance_ != nullptr && canRun() ? juce::jmax (0, instance_->getLatencySamples()) : 0);

    tail_.store (instance_ != nullptr && canRun() ? instance_->getTailLengthSeconds() : 0.0);

    if (! juce::MessageManager::existsAndIsCurrentThread())
    {
        triggerAsyncUpdate();
        return;
    }

    if (const int now = latencySamples(); now != notifiedLatency_)
    {
        notifiedLatency_ = now;
        listener_.slotLatencyChanged (now);
    }
}

void PluginSlot::audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details)
{
    if (details.latencyChanged)
        triggerAsyncUpdate();
}

void PluginSlot::audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int parameterIndex)
{
    touchedParameter_.store (parameterIndex);
    triggerAsyncUpdate();
}

void PluginSlot::handleAsyncUpdate()
{
    updateLatency();

    const int touched = touchedParameter_.exchange (-1);
    if (instance_ != nullptr && juce::isPositiveAndBelow (touched, instance_->getParameters().size()))
        if (const auto* p = instance_->getParameters()[touched]; isControl (*instance_, *p))
            listener_.slotControlTouched (controlId (*p));
}

} // namespace lufs
