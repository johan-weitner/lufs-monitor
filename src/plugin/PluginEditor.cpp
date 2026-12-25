#include "PluginEditor.h"

LufsMonitorEditor::LufsMonitorEditor (LufsMonitorProcessor& p)
    : AudioProcessorEditor (p), processor_ (p)
{
    setResizable (false, false);
    setSize (kWidth, kHeight);
}

void LufsMonitorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e2227));
    g.setColour (juce::Colours::white);
    g.drawText ("LUFS Monitor", getLocalBounds().reduced (24), juce::Justification::topLeft);
}
