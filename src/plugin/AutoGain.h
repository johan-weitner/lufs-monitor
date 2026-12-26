#pragma once
#include <atomic>
#include <limits>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "CaptureBuffer.h"
#include "PluginSlot.h"
#include "TransportTracker.h"

namespace lufs {

enum class AutoState { Idle, Armed, Capturing, Searching, Done, OutOfRange, Failed };
enum class AutoFailure { None, TooShort, Silent, CopyFailed, SampleRateChanged, OutOfMemory, NoEffect, Quieter, EmptyRange };

struct AutoRequest
{
    juce::String controlId;
    float rangeLo, rangeHi;         // normalised
    float targetLufs;
    bool expectRising;              // known to get louder upwards, so falling is an error
    juce::String controlHint;       // the usual cause when the control does not work; may be empty
};

/** Everything the editor needs to show. */
struct AutoSnapshot
{
    static constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

    AutoState state = AutoState::Idle;
    AutoFailure failure = AutoFailure::None;
    double capturedSeconds = 0.0;
    bool hasTransport = true;       // false: the capture has to be ended by hand
    int tryNumber = 0, maxTries = 10;
    float lastTryLufs = kNaN;       // NaN before the first try completes
    float resultValue = 0.0f;       // normalised; in Done and OutOfRange
    float resultLufs = kNaN;        // predicted; in Done and OutOfRange
    bool atRangeLimit = false;
    juce::String controlName, controlHint;

    bool isBusy() const noexcept
    {
        return state == AutoState::Armed || state == AutoState::Capturing || state == AutoState::Searching;
    }
};

/** Records one pass of the unprocessed mix, then finds the setting of one
    control of the hosted plugin that puts it on target, by rendering the
    recording through a private copy of the plugin on a background thread.

    Message-thread only, except prepare() and audioBlock(). */
class AutoGain final : private juce::Thread, private juce::Timer, private juce::AsyncUpdater
{
public:
    explicit AutoGain (PluginSlot&);
    ~AutoGain() override;

    /** Starts waiting for playback. False without a running plugin or if it lacks the control. */
    bool arm (const AutoRequest&);
    /** Ends the capture by hand, for hosts without transport. */
    void finishCapture();
    /** Back to Idle from any state, with the control as it was before Auto. */
    void cancel();
    /** The plugin was loaded, removed or swapped, or another control was chosen. */
    void slotChanged();

    AutoSnapshot snapshot() const;
    static juce::String statusText (const AutoSnapshot&, const juce::String& valueText);

    /** From the host's prepareToPlay, on any thread. */
    void prepare (double sampleRate, int numChannels);
    /** Audio thread, once per block, with the input before the plugin has processed it. */
    void audioBlock (const float* const* input, int numChannels, int numFrames,
                     bool hasTransport, bool isPlaying, TransportAction) noexcept;

private:
    enum class Phase { Off, Armed, Capturing, Ended };      // what the audio thread should do
    struct Outcome { AutoState state; AutoFailure failure; float value, lufs; bool atRangeLimit; };

    void timerCallback() override;
    void run() override;
    void handleAsyncUpdate() override;  // prepares the copy for the next try
    bool prepareCopy();                 // search thread; false if asked to stop while waiting
    Outcome search();

    void setPhase (Phase) noexcept;
    void endCapture();                  // Capturing -> Searching or Failed
    void finishSearch();
    void stopWork();                    // joins the thread, frees the copy and the recording
    void fail (AutoFailure);
    void setLiveControl (float value);
    bool formatChanged() const noexcept;

    static constexpr int kMaxTries = 10;
    static constexpr double kMinSeconds = 3.0, kMaxSeconds = 30.0 * 60.0;
    static constexpr double kChunkSeconds = 10.0, kHeadroomSeconds = 20.0;
    static constexpr int kRenderBlock = 512;

    PluginSlot& slot_;
    AutoRequest request_ {};
    AutoSnapshot shown_;                // message thread
    float valueBefore_ = 0.0f;

    std::atomic<double> sampleRate_ { 48000.0 };
    std::atomic<int> numChannels_ { 2 };

    // The audio thread only tries this lock. The message thread holds it while
    // changing the phase or the recording's format, never while allocating headroom.
    juce::SpinLock captureLock_;
    CaptureBuffer capture_;
    std::atomic<Phase> phase_ { Phase::Off };
    std::atomic<bool> hasTransport_ { true };

    // Search thread
    std::unique_ptr<juce::AudioPluginInstance> copy_;
    int controlSteps_ = 0;
    juce::WaitableEvent copyPrepared_;
    std::atomic<int> tryNumber_ { 0 };
    std::atomic<float> lastTryLufs_ { AutoSnapshot::kNaN };
    Outcome outcome_ {};
    std::atomic<bool> searchFinished_ { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutoGain)
};

} // namespace lufs
