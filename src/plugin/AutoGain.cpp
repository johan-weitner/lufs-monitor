#include "AutoGain.h"
#include <cmath>
#include "LoudnessMeter.h"
#include "OfflineRenderer.h"
#include "TargetSearch.h"

namespace lufs {

AutoGain::AutoGain (PluginSlot& slot) : juce::Thread ("LUFS Monitor Auto"), slot_ (slot) {}

AutoGain::~AutoGain()
{
    stopTimer();
    stopWork();
}

namespace {
int stepsOf (const juce::AudioProcessorParameter& control)
{
    return control.isDiscrete() ? control.getNumSteps() : 0;
}
}

//==============================================================================
bool AutoGain::arm (const AutoRequest& request)
{
    cancel();

    const auto* control = slot_.findControl (request.controlId);
    if (control == nullptr || ! slot_.canRun())
        return false;

    request_ = request;
    valueBefore_ = control->getValue();
    shown_ = {};
    shown_.maxTries = kMaxTries;
    shown_.controlName = control->getName (64);
    shown_.controlHint = request.controlHint;

    // Say so now rather than after the song has been played.
    SearchConfig range;
    range.lo = request.rangeLo;
    range.hi = request.rangeHi;
    range.numSteps = stepsOf (*control);
    if (! TargetSearch::hasValueInRange (range))
    {
        fail (AutoFailure::EmptyRange);
        return true;
    }

    const double rate = sampleRate_.load();
    {
        const juce::SpinLock::ScopedLockType lock (captureLock_);
        capture_.configure (rate, numChannels_.load(), (std::int64_t) (kMaxSeconds * rate), (int) (kChunkSeconds * rate));
    }
    if (! capture_.ensureHeadroom ((std::int64_t) (kHeadroomSeconds * rate)))
    {
        fail (AutoFailure::OutOfMemory);
        return true;
    }

    shown_.state = AutoState::Armed;
    hasTransport_.store (true);
    setPhase (Phase::Armed);
    startTimerHz (20);
    return true;
}

void AutoGain::finishCapture()
{
    if (shown_.state != AutoState::Capturing && phase_.load() != Phase::Capturing)
        return;
    setPhase (Phase::Ended);
    endCapture();
}

void AutoGain::cancel()
{
    const bool wasRunning = shown_.isBusy();
    stopTimer();
    stopWork();
    if (wasRunning)
        setLiveControl (valueBefore_);
    shown_ = {};
}

void AutoGain::slotChanged()
{
    stopTimer();
    stopWork();
    shown_ = {};
}

AutoSnapshot AutoGain::snapshot() const
{
    auto s = shown_;
    s.capturedSeconds = capture_.sampleRate() > 0 ? (double) capture_.length() / capture_.sampleRate() : 0.0;
    s.hasTransport = hasTransport_.load();
    s.tryNumber = tryNumber_.load();
    s.lastTryLufs = lastTryLufs_.load();
    return s;
}

//==============================================================================
void AutoGain::prepare (double sampleRate, int numChannels)
{
    sampleRate_.store (sampleRate);
    numChannels_.store (juce::jlimit (1, CaptureBuffer::kMaxChannels, numChannels));

    const juce::SpinLock::ScopedLockType lock (captureLock_);
    if (formatChanged() && phase_.load() != Phase::Off)
        phase_.store (Phase::Ended);        // the timer reports it
}

bool AutoGain::formatChanged() const noexcept
{
    return ! juce::exactlyEqual (sampleRate_.load(), capture_.sampleRate()) || numChannels_.load() != capture_.numChannels();
}

void AutoGain::audioBlock (const float* const* input, int numChannels, int numFrames,
                           bool hasTransport, bool isPlaying, TransportAction action) noexcept
{
    if (phase_.load (std::memory_order_acquire) == Phase::Off)
        return;

    const juce::SpinLock::ScopedTryLockType lock (captureLock_);
    if (! lock.isLocked())
        return;

    hasTransport_.store (hasTransport, std::memory_order_relaxed);
    auto phase = phase_.load (std::memory_order_relaxed);

    if (phase == Phase::Armed && (isPlaying || ! hasTransport))
        phase = Phase::Capturing;           // whatever the action says, this is the first block
    else if (phase == Phase::Capturing && action != TransportAction::Measure)
        phase = Phase::Ended;               // stopped, or jumped somewhere else

    if (phase == Phase::Capturing)
    {
        capture_.write (input, numChannels, numFrames);
        if (capture_.isFull() || capture_.overran())
            phase = Phase::Ended;
    }

    phase_.store (phase, std::memory_order_release);
}

void AutoGain::setPhase (Phase phase) noexcept
{
    const juce::SpinLock::ScopedLockType lock (captureLock_);
    phase_.store (phase, std::memory_order_release);
}

//==============================================================================
void AutoGain::timerCallback()
{
    if (formatChanged())
    {
        fail (AutoFailure::SampleRateChanged);
        return;
    }

    if (shown_.state == AutoState::Searching)
    {
        if (searchFinished_.load (std::memory_order_acquire))
            finishSearch();
        return;
    }

    const auto phase = phase_.load (std::memory_order_acquire);
    if (phase == Phase::Ended)
    {
        endCapture();
    }
    else if (phase == Phase::Capturing)
    {
        shown_.state = AutoState::Capturing;
        if (! capture_.ensureHeadroom ((std::int64_t) (kHeadroomSeconds * capture_.sampleRate())))
            fail (AutoFailure::OutOfMemory);
    }
}

void AutoGain::endCapture()
{
    if (formatChanged())
        return fail (AutoFailure::SampleRateChanged);
    if (capture_.overran())
        return fail (AutoFailure::OutOfMemory);
    if ((double) capture_.length() < kMinSeconds * capture_.sampleRate())
        return fail (AutoFailure::TooShort);

    juce::String error;
    copy_ = slot_.createCopy (capture_.sampleRate(), kRenderBlock, error);
    const auto* control = copy_ != nullptr ? PluginSlot::findControlIn (*copy_, request_.controlId) : nullptr;
    if (control == nullptr)
        return fail (AutoFailure::CopyFailed);

    controlSteps_ = stepsOf (*control);
    tryNumber_.store (1);
    searchFinished_.store (false);
    shown_.state = AutoState::Searching;
    startThread();
}

void AutoGain::run()
{
    outcome_ = search();
    searchFinished_.store (true, std::memory_order_release);
}

AutoGain::Outcome AutoGain::search()
{
    const auto failed = [] (AutoFailure f) { return Outcome { AutoState::Failed, f, 0.0f, AutoSnapshot::kNaN, false }; };

    // Silence is judged on the recording: a control may well mute one end of its range.
    {
        LoudnessMeter meter;
        meter.prepare (capture_.sampleRate(), capture_.numChannels());
        juce::AudioBuffer<float> buffer (capture_.numChannels(), 4096);
        const auto length = capture_.length();
        for (std::int64_t pos = 0; pos < length && ! threadShouldExit(); pos += buffer.getNumSamples())
        {
            const int n = (int) juce::jmin<std::int64_t> (buffer.getNumSamples(), length - pos);
            capture_.read (pos, buffer.getArrayOfWritePointers(), n);
            meter.process (buffer.getArrayOfReadPointers(), buffer.getNumChannels(), n);
        }
        if (std::isnan (meter.integratedLufs()))
            return failed (AutoFailure::Silent);
    }

    SearchConfig config;
    config.target = request_.targetLufs;
    config.lo = request_.rangeLo;
    config.hi = request_.rangeHi;
    config.numSteps = controlSteps_;
    config.maxTries = kMaxTries;
    TargetSearch search (config);
    auto& control = *PluginSlot::findControlIn (*copy_, request_.controlId);

    while (search.status() == SearchStatus::NeedsTry)
    {
        tryNumber_.store (search.triesUsed() + 1);
        if (search.triesUsed() > 0 && ! prepareCopy())
            return failed (AutoFailure::None);

        const auto result = renderLoudness (*copy_, control, (float) search.nextValue(), capture_, kRenderBlock,
                                            [this] { return threadShouldExit(); });
        if (result.cancelled)
            return failed (AutoFailure::None);      // nobody looks at it

        lastTryLufs_.store (result.lufs);
        search.report (result.lufs);

        // Both ends are known after the second try: does the control work at all?
        if (search.triesUsed() == 2 && search.status() != SearchStatus::Done)
        {
            const double rise = search.lufsAtHi() - search.lufsAtLo();
            if (std::abs (rise) <= config.tolerance)
                return failed (AutoFailure::NoEffect);
            if (request_.expectRising && rise < 0.0)
                return failed (AutoFailure::Quieter);
        }
    }

    // The first two tries are the ends of the range, so equality is exact.
    const bool atLimit = search.triesUsed() <= 2;
    return { search.status() == SearchStatus::Done ? AutoState::Done : AutoState::OutOfRange, AutoFailure::None,
             (float) search.bestValue(), (float) search.bestLufs(), atLimit };
}

bool AutoGain::prepareCopy()
{
    // Preparing a hosted plugin belongs on the message thread. Wait in short
    // steps, so stopWork() can end the search from there at any time.
    copyPrepared_.reset();
    triggerAsyncUpdate();
    while (! threadShouldExit())
        if (copyPrepared_.wait (20))
            return true;
    return false;
}

void AutoGain::handleAsyncUpdate()
{
    if (copy_ != nullptr)
    {
        prepareForRender (*copy_, capture_.sampleRate(), kRenderBlock);
        copyPrepared_.signal();
    }
}

void AutoGain::finishSearch()
{
    const auto outcome = outcome_;
    if (outcome.state == AutoState::Failed)
        return fail (outcome.failure);

    stopTimer();
    stopWork();
    setLiveControl (outcome.value);
    shown_.state = outcome.state;
    shown_.resultValue = outcome.value;
    shown_.resultLufs = outcome.lufs;
    shown_.atRangeLimit = outcome.atRangeLimit;
}

void AutoGain::fail (AutoFailure failure)
{
    stopTimer();
    stopWork();
    setLiveControl (valueBefore_);
    shown_.state = AutoState::Failed;
    shown_.failure = failure;
}

void AutoGain::stopWork()
{
    setPhase (Phase::Off);

    // Rendering checks for exit once per block, so this is quick. Never force-kill:
    // the thread may be inside the plugin's code.
    signalThreadShouldExit();
    waitForThreadToExit (-1);
    cancelPendingUpdate();
    copy_.reset();

    {
        const juce::SpinLock::ScopedLockType lock (captureLock_);
        capture_.configure (capture_.sampleRate(), capture_.numChannels(), 0, 1);     // frees the recording
    }
    tryNumber_.store (0);
    lastTryLufs_.store (AutoSnapshot::kNaN);
}

void AutoGain::setLiveControl (float value)
{
    if (auto* control = slot_.findControl (request_.controlId); control != nullptr && ! juce::exactlyEqual (control->getValue(), value))
    {
        control->beginChangeGesture();
        control->setValueNotifyingHost (value);
        control->endChangeGesture();
    }
}

//==============================================================================
juce::String AutoGain::statusText (const AutoSnapshot& s, const juce::String& valueText)
{
    const auto dash = juce::String::fromUTF8 (" \xe2\x80\x94 ");
    const auto lufs = [] (float v)
    {
        return juce::String (v, 1).replace ("-", juce::String::fromUTF8 ("\xe2\x88\x92")) + " LUFS";
    };

    switch (s.state)
    {
        case AutoState::Idle:       return "Play the song once, then stop.";
        case AutoState::Armed:      return juce::String::fromUTF8 ("Waiting for playback\xe2\x80\xa6");
        case AutoState::Searching:  return "Try " + juce::String (juce::jmax (1, s.tryNumber)) + " of " + juce::String (s.maxTries);
        case AutoState::Done:       return "Set to " + valueText + dash + "predicted " + lufs (s.resultLufs);

        case AutoState::Capturing:
        {
            const int seconds = (int) s.capturedSeconds;
            return "Recording " + juce::String (seconds / 60) + ":" + juce::String (seconds % 60).paddedLeft ('0', 2)
                 + dash + "stop to finish";
        }

        case AutoState::OutOfRange:
            return "Closest: " + lufs (s.resultLufs) + " at " + valueText + (s.atRangeLimit ? " (range limit)" : "");

        case AutoState::Failed:
            break;
    }

    const auto hint = s.controlHint.isEmpty() ? juce::String() : dash + s.controlHint;
    switch (s.failure)
    {
        case AutoFailure::TooShort:             return "Recording too short";
        case AutoFailure::Silent:               return "Recording is silent";
        case AutoFailure::CopyFailed:           return "Plugin could not be copied for the search";
        case AutoFailure::SampleRateChanged:    return "Sample rate changed" + dash + "record again";
        case AutoFailure::OutOfMemory:          return "Ran out of memory while recording";
        case AutoFailure::NoEffect:             return s.controlName + " does not change the loudness" + hint;
        case AutoFailure::Quieter:              return s.controlName + " makes the song quieter" + hint;
        case AutoFailure::EmptyRange:           return s.controlName + " has no setting inside this range";
        case AutoFailure::None:                 break;
    }
    return {};
}

} // namespace lufs
