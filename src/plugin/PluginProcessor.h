#pragma once
#include <atomic>
#include <juce_audio_utils/juce_audio_utils.h>
#include "History.h"
#include "LoudnessMeter.h"
#include "TransportTracker.h"

/** Pass-through processor that measures integrated loudness while the host
    plays and publishes the reading for the editor. Never modifies the audio. */
class LufsMonitorProcessor final : public juce::AudioProcessor
{
public:
    static constexpr int kHistoryCapacity = 36000;    // one hour at one point per 100 ms
    static constexpr const char* kTargetId = "target";

    LufsMonitorProcessor();

    juce::AudioProcessorValueTreeState apvts;

    float targetLufs() const noexcept;
    float integratedLufs() const noexcept;            // NaN = no reading yet
    float measuredSeconds() const noexcept;
    bool  isMeasuring() const noexcept;               // was the last block measured?
    void  requestReset() noexcept;                    // any thread; applied at the next block
    bool  isResetPending() const noexcept;            // requested but no block has run since
    std::uint32_t blockCounter() const noexcept;      // advances on every audio callback
    const lufs::History<kHistoryCapacity>& history() const noexcept { return history_; }

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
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
    double getTailLengthSeconds() const override { return 0.0; }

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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LufsMonitorProcessor)
};
