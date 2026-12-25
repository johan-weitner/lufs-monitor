#include "Readout.h"
#include "Theme.h"
#include <cmath>

namespace {
/** Rounds to one decimal and removes negative zero. */
float roundedToTenth (float v)
{
    const float r = std::round (v * 10.0f) / 10.0f;
    return r == 0.0f ? 0.0f : r;
}
}

juce::String formatLufs (float lufs)
{
    if (! std::isfinite (lufs))
        return "--.-";
    return juce::String (roundedToTenth (lufs), 1);
}

juce::String formatDelta (float deltaLU)
{
    if (! std::isfinite (deltaLU))
        return {};
    const float r = roundedToTenth (deltaLU);
    return theme::delta() + " " + (r > 0.0f ? "+" : "") + juce::String (r, 1) + " LU";
}

juce::String formatTime (float seconds)
{
    const int total = std::isfinite (seconds) && seconds > 0.0f ? static_cast<int> (seconds) : 0;
    return juce::String (total / 60).paddedLeft ('0', 2) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
}

void Readout::setValues (float integratedLufs, float deltaLU)
{
    auto lufsText = formatLufs (integratedLufs);
    auto deltaText = formatDelta (deltaLU);
    if (lufsText == lufsText_ && deltaText == deltaText_)
        return;
    lufsText_ = std::move (lufsText);
    deltaText_ = std::move (deltaText);
    delta_ = deltaLU;
    repaint();
}

void Readout::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    const auto colour = theme::toColour (lufs::deltaToColour (delta_));

    auto caption = area.removeFromTop (20.0f);
    g.setColour (theme::dimText);
    g.setFont (theme::font (13.0f, true));
    g.drawText ("MEASURED LUFS-I", caption, juce::Justification::centredLeft);

    area.removeFromTop (6.0f);
    auto box = area.removeFromTop (84.0f);
    g.setColour (theme::panel);
    g.fillRoundedRectangle (box, 8.0f);
    g.setColour (theme::panelOutline);
    g.drawRoundedRectangle (box.reduced (0.5f), 8.0f, 1.0f);

    auto inner = box.reduced (18.0f, 6.0f);
    auto unit = inner.removeFromRight (96.0f);
    g.setColour (colour);
    g.setFont (theme::font (64.0f, true));
    g.drawText (lufsText_, inner, juce::Justification::centredRight);
    g.setFont (theme::font (24.0f, true));
    g.drawText ("LUFS-I", unit.withTrimmedTop (22.0f), juce::Justification::centredRight);

    area.removeFromTop (8.0f);
    auto pill = area.removeFromTop (28.0f);
    g.setFont (theme::font (16.0f, true));
    if (deltaText_.isEmpty())
    {
        g.setColour (theme::dimText);
        g.drawText ("WAITING FOR AUDIO", pill, juce::Justification::centredRight);
    }
    else
    {
        g.setColour (colour);
        g.drawText (deltaText_, pill, juce::Justification::centredRight);
    }
}
