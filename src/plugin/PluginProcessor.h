#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <juce_audio_utils/juce_audio_utils.h>
#include "AutoGain.h"
#include "History.h"
#include "LoudnessMeter.h"
#include "PluginSlot.h"
#include "TransportTracker.h"

/** Runs the audio through the hosted plugin, if there is one, measures the
    integrated loudness of the result while the host plays, and publishes the
    reading for the editor. Without a hosted plugin the audio is never modified. */
class LufsMonitorProcessor final : public juce::AudioProcessor,
                                   private lufs::PluginSlot::Listener
{
public:
    static constexpr int kHistoryCapacity = 36000;    // one hour at one point per 100 ms
    static constexpr const char* kTargetId = "target";

    LufsMonitorProcessor();
    ~LufsMonitorProcessor() override;

    juce::AudioProcessorValueTreeState apvts;

    float targetLufs() const noexcept;
    float integratedLufs() const noexcept;            // NaN = no reading yet
    float measuredSeconds() const noexcept;
    bool  isMeasuring() const noexcept;               // was the last block measured?
    void  requestReset() noexcept;                    // any thread; applied at the next block
    bool  isResetPending() const noexcept;            // requested but no block has run since
    std::uint32_t blockCounter() const noexcept;      // advances on every audio callback
    const lufs::History<kHistoryCapacity>& history() const noexcept { return history_; }

    //==============================================================================
    // Hosted plugin. Message thread only.

    lufs::PluginSlot& slot() noexcept                 { return slot_; }
    lufs::AutoGain& autoGain() noexcept               { return autoGain_; }

    bool loadHosted (const juce::PluginDescription&, juce::String& error);
    void removeHosted();                              // also forgets a missing plugin
    /** Name of a saved plugin that could not be loaded, or empty. Its settings
        are kept and saved again until another plugin is loaded or it is removed. */
    juce::String missingPluginName() const;
    juce::String lastLoadError() const                { return lastLoadError_; }

    juce::String controlId() const;                   // empty = none chosen
    void setControlId (const juce::String&);          // resets the range and stops a running Auto
    juce::Range<float> controlRange() const;
    void setControlRange (juce::Range<float>);        // normalised
    /** While learning, the next knob grabbed in the hosted window becomes the control. */
    bool learning() const noexcept                    { return learning_; }
    void setLearning (bool shouldLearn) noexcept      { learning_ = shouldLearn; }
    bool startAuto();

    /** Called just before the hosted instance goes away, so its window can close first. */
    std::function<void()> beforeSlotChange;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override                  { slot_.release(); }
    void setNonRealtime (bool) noexcept override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "LUFS Monitor"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return slot_.tailSeconds(); }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

private:
    void clearMeasurement() noexcept;                 // audio thread
    void applyPendingReset() noexcept;                // audio thread
    void publish() noexcept;

    void slotLatencyChanged (int samples) override;
    void slotControlTouched (const juce::String& controlId) override;
    void restoreHosted();                             // message thread; from hostedXml_
    void markSessionChanged();
    std::unique_ptr<juce::XmlElement> createHostedXml() const;

    lufs::LoudnessMeter meter_;
    lufs::TransportTracker tracker_;
    lufs::History<kHistoryCapacity> history_;

    std::atomic<float>* target_ = nullptr;
    std::atomic<float> integrated_;
    std::atomic<float> seconds_ { 0.0f };
    std::atomic<bool> measuring_ { false };
    std::atomic<bool> resetRequested_ { false };
    std::atomic<std::uint32_t> blockCounter_ { 0 };

    int historyInterval_ = 4800;                      // samples per history point
    int samplesSinceHistoryPoint_ = 0;

    lufs::PluginSlot slot_ { *this };
    lufs::AutoGain autoGain_ { slot_ };
    juce::String lastLoadError_;
    bool learning_ = false;

    juce::CriticalSection stateLock_;                 // hosts may save and restore from any thread
    juce::String controlId_;
    juce::Range<float> controlRange_ { 0.0f, 1.0f };
    /** Saved plugin state that is not in the slot: waiting for the message
        thread, or kept because the plugin is missing. */
    std::unique_ptr<juce::XmlElement> hostedXml_;
    /** A restore is due on the message thread. Without hostedXml_ it will empty the slot. */
    bool restorePending_ = false;
    juce::String missingName_;

    std::shared_ptr<bool> alive_ = std::make_shared<bool> (true);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LufsMonitorProcessor)
};
