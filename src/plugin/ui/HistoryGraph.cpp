#include "HistoryGraph.h"
#include "Theme.h"
#include <cmath>

HistoryGraph::HistoryGraph (const LufsMonitorProcessor& p) : processor_ (p) {}

void HistoryGraph::refresh()
{
    const auto& history = processor_.history();
    const int size = history.size();
    const auto generation = history.generation();
    const float target = processor_.targetLufs();
    if (size == lastSize_ && generation == lastGeneration_ && juce::exactlyEqual (target, lastTarget_))
        return;
    lastSize_ = size;
    lastGeneration_ = generation;
    lastTarget_ = target;
    repaint();
}

void HistoryGraph::setCleared (bool shouldBeCleared)
{
    if (cleared_ == shouldBeCleared)
        return;
    cleared_ = shouldBeCleared;
    repaint();
}

void HistoryGraph::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (theme::panelOutline);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f, 1.0f);

    auto plot = bounds.reduced (10.0f, 8.0f);
    const auto labels = plot.removeFromLeft (46.0f);
    const float target = processor_.targetLufs();
    const float top = target + kRangeLU, bottom = target - kRangeLU;
    auto yFor = [&] (float lufs)
    {
        return juce::jmap (juce::jlimit (bottom, top, lufs), bottom, top, plot.getBottom(), plot.getY());
    };

    // Grid every 4 LU, labelled in LUFS.
    g.setFont (theme::font (11.0f));
    for (float offset : { -8.0f, -4.0f, 0.0f, 4.0f, 8.0f })
    {
        const float y = yFor (target + offset);
        g.setColour (theme::grid);
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (theme::dimText);
        g.drawText (juce::String (target + offset, 1),
                    juce::Rectangle<float> (labels.getX(), y - 7.0f, labels.getWidth() - 6.0f, 14.0f),
                    juce::Justification::centredRight);
    }

    // Dashed target line.
    {
        const float y = yFor (target);
        const float dashes[] = { 6.0f, 4.0f };
        g.setColour (theme::toColour (lufs::kGreen).withAlpha (0.8f));
        g.drawDashedLine (juce::Line<float> (plot.getX(), y, plot.getRight(), y), dashes, 2, 1.0f);
    }

    const auto& history = processor_.history();
    const int size = juce::jmin (history.size(), LufsMonitorProcessor::kHistoryCapacity);
    if (size < 1 || cleared_)
        return;

    // One vertex per pixel column at most; the whole pass always fills the width.
    const int columns = juce::jmax (2, juce::jmin (size, static_cast<int> (plot.getWidth())));
    juce::Path line;
    bool started = false;
    for (int c = 0; c < columns; ++c)
    {
        const int index = size == 1 ? 0 : juce::roundToInt (static_cast<double> (c) * (size - 1) / (columns - 1));
        const float value = history.at (index);
        if (std::isnan (value))
            continue;
        const float x = plot.getX() + plot.getWidth() * static_cast<float> (c) / static_cast<float> (columns - 1);
        const float y = yFor (value);
        if (! started) { line.startNewSubPath (x, y); started = true; }
        else           line.lineTo (x, y);
    }
    if (! started)
        return;

    juce::Path fill (line);
    fill.lineTo (plot.getRight(), plot.getBottom());
    fill.lineTo (plot.getX(), plot.getBottom());
    fill.closeSubPath();
    g.setColour (theme::text.withAlpha (0.08f));
    g.fillPath (fill);
    g.setColour (theme::text.withAlpha (0.9f));
    g.strokePath (line, juce::PathStrokeType (1.6f));
}
