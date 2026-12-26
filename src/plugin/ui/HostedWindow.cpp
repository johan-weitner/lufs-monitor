#include "HostedWindow.h"
#include "Theme.h"

HostedWindow::HostedWindow (juce::AudioPluginInstance& instance, std::function<void()> onClose)
    : DocumentWindow (instance.getName(), theme::background, DocumentWindow::closeButton),
      onClose_ (std::move (onClose))
{
    juce::AudioProcessorEditor* editor = instance.createEditorAndMakeActive();
    if (editor == nullptr)
        editor = new juce::GenericAudioProcessorEditor (instance);

    setUsingNativeTitleBar (true);
    setResizable (editor->isResizable(), false);
    setContentOwned (editor, true);
    setAlwaysOnTop (true);          // or it would vanish behind the host's window
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

HostedWindow::~HostedWindow()
{
    clearContentComponent();
}

void HostedWindow::closeButtonPressed()
{
    // The callback destroys this window, so let the click finish first.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<HostedWindow> (this)]
                                     { if (safe != nullptr) { const auto close = safe->onClose_; close(); } });
}
