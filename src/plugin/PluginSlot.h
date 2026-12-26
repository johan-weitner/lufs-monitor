#pragma once
#include <atomic>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>

namespace lufs {

/** Hosts one third-party VST3 in the signal path.

    Everything is message-thread only except process(), latencySamples(),
    isLoaded(), canRun(), and prepare()/release(), which the host may call from elsewhere. */
class PluginSlot final : private juce::AudioProcessorListener,
                         private juce::AsyncUpdater
{
public:
    /** Called on the message thread. */
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void slotLatencyChanged (int samples) = 0;
        /** The user grabbed this control in the hosted plugin's window. */
        virtual void slotControlTouched (const juce::String& controlId) = 0;
    };

    explicit PluginSlot (Listener&);
    ~PluginSlot() override;

    /** VST3 bundles in the standard folders, by file name, without loading any.
        Leaves out LUFS Monitor itself. */
    static juce::Array<juce::File> listBundles();

    /** The plugins inside one bundle, usually one. Empty, with an error, if unreadable. */
    juce::Array<juce::PluginDescription> describe (const juce::File& bundle, juce::String& error);

    /** Replaces the content of the slot. On failure returns false, sets error
        and keeps the previous content. Applies `state` if it is not empty. */
    bool load (const juce::PluginDescription&, juce::AudioChannelSet layout, double sampleRate, int blockSize,
               const juce::MemoryBlock& state, juce::String& error);
    void unload();

    bool isLoaded() const noexcept                          { return hasInstance_.load(); }     // any thread
    /** False when empty, or when the plugin rejected the current channel layout. */
    bool canRun() const noexcept                            { return runnable_.load (std::memory_order_acquire); }
    juce::String name() const                               { return isLoaded() ? description_.name : juce::String(); }
    juce::PluginDescription description() const             { return description_; }
    juce::AudioPluginInstance* instance() const noexcept    { return instance_.get(); }
    juce::MemoryBlock saveState() const;

    /** A second, independent instance with the same settings, set up for
        offline use. Null, with an error, on failure. */
    std::unique_ptr<juce::AudioPluginInstance> createCopy (double sampleRate, int blockSize, juce::String& error);

    /** The parameters that can be searched: automatable, without the bypass switch. */
    juce::Array<juce::AudioProcessorParameter*> controls() const;
    juce::AudioProcessorParameter* findControl (const juce::String& id) const;
    static juce::AudioProcessorParameter* findControlIn (juce::AudioProcessor&, const juce::String& id);
    static juce::String controlId (const juce::AudioProcessorParameter&);
    /** The control's own text for a normalised value, with its unit: "7.4 dB". */
    static juce::String valueText (const juce::AudioProcessorParameter&, float normalisedValue);

    void prepare (juce::AudioChannelSet layout, double sampleRate, int blockSize);
    void release();
    void setNonRealtime (bool) noexcept;

    /** Audio thread. Processes in place. Returns false and leaves the buffer
        alone when there is nothing to run or the plugin is just being swapped. */
    bool process (juce::AudioBuffer<float>&, bool bypassed, juce::AudioPlayHead* = nullptr) noexcept;
    double tailSeconds() const noexcept                     { return tail_.load (std::memory_order_relaxed); }
    int latencySamples() const noexcept                     { return latency_.load (std::memory_order_relaxed); }

private:
    static bool applyLayout (juce::AudioProcessor&, const juce::AudioChannelSet&);
    std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription&, const juce::AudioChannelSet&,
                                                       double sampleRate, int blockSize,
                                                       const juce::MemoryBlock& state, juce::String& error);
    void swapIn (std::unique_ptr<juce::AudioPluginInstance>, bool runnable, int blockSize);
    void updateLatency();       // recomputes, and tells the listener if it changed

    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override;
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int parameterIndex) override;
    void handleAsyncUpdate() override;

    Listener& listener_;
    juce::AudioPluginFormatManager formats_;
    juce::PluginDescription description_;
    std::unique_ptr<juce::AudioPluginInstance> instance_;
    juce::AudioChannelSet layout_;

    juce::CriticalSection structureLock_;       // load/unload/prepare/release against each other
    juce::SpinLock processLock_;                // held briefly around a swap; the audio thread only tries it
    int preparedBlockSize_ = 0;
    std::atomic<bool> hasInstance_ { false };
    std::atomic<bool> runnable_ { false };
    std::atomic<bool> nonRealtime_ { false };
    std::atomic<int> latency_ { 0 };
    std::atomic<double> tail_ { 0.0 };
    int notifiedLatency_ = 0;                   // message thread
    std::atomic<int> touchedParameter_ { -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginSlot)
};

} // namespace lufs
