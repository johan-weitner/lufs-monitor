#pragma once
#include <functional>
#include <juce_audio_processors/juce_audio_processors.h>

/** Floating window with the hosted plugin's own editor, or a plain list of
    sliders if it has none. Must be destroyed before the plugin instance. */
class HostedWindow final : public juce::DocumentWindow
{
public:
    HostedWindow (juce::AudioPluginInstance&, std::function<void()> onClose);
    ~HostedWindow() override;

    void closeButtonPressed() override;

private:
    std::function<void()> onClose_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HostedWindow)
};
