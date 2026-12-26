#pragma once
#include <memory>
#include "../PluginProcessor.h"
#include "HostedWindow.h"

/** Loads the limiter, chooses its loudness control and range, and runs Auto. */
class LimiterStrip final : public juce::Component
{
public:
    static constexpr int kHeight = 90;

    explicit LimiterStrip (LufsMonitorProcessor&);
    ~LimiterStrip() override;

    /** Pulls the current state from the processor. Called from the editor's timer. */
    void refresh();

    void chooseBundle (const juce::File&);
    void chooseControl (int index);
    void clickAuto();
    void clickOpen();
    void clickRemove();

    /** What the strip currently says, for checks that do not need a screen. */
    juce::String shownPluginName() const    { return nameLabel_.getText(); }
    juce::String shownStatus() const        { return statusLabel_.getText(); }
    juce::String shownControl() const       { return controlBox_.getSelectedId() >= kFirstControl ? controlBox_.getText() : juce::String(); }
    juce::String autoButtonText() const     { return autoButton_.getButtonText(); }
    bool autoEnabled() const                { return autoButton_.isEnabled(); }
    juce::StringArray controlNames() const  { return controlNames_; }
    juce::String rangeText() const          { return rangeLabel_.getText(); }
    bool hostedWindowOpen() const           { return window_ != nullptr; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int kLearnItem = 1, kFirstControl = 2;     // ComboBox ids

    void showLoadMenu();
    void loadPlugin (const juce::PluginDescription&);
    void rebuildControls();
    juce::String statusText (const lufs::AutoSnapshot&) const;

    LufsMonitorProcessor& processor_;
    juce::TextButton loadButton_ { "Load plugin" }, openButton_ { "Open" }, removeButton_ { "Remove" }, autoButton_ { "Auto" };
    juce::Label nameLabel_, statusLabel_, rangeLabel_;
    juce::ComboBox controlBox_;
    juce::Slider rangeSlider_ { juce::Slider::TwoValueHorizontal, juce::Slider::NoTextBox };
    std::unique_ptr<HostedWindow> window_;

    const juce::AudioPluginInstance* shownInstance_ = nullptr;
    juce::StringArray controlNames_;
    juce::String loadError_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterStrip)
};
