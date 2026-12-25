#include "ArcMeter.h"
#include "Readout.h"
#include "Theme.h"
#include <cmath>

float needlePosition (float deltaLU)
{
    if (std::isnan (deltaLU))
        return 0.5f;
    return juce::jlimit (0.0f, 1.0f, 0.5f + deltaLU / (2.0f * ArcMeter::kRangeLU));
}

void ArcMeter::setDelta (float deltaLU)
{
    const bool same = (std::isnan (deltaLU) && std::isnan (delta_)) || std::abs (deltaLU - delta_) < 0.005f;
    if (same)
        return;
    delta_ = deltaLU;
    repaint();
}

void ArcMeter::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 10.0f);
    g.setColour (theme::panelOutline);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 10.0f, 1.0f);

    // The scale is a shallow arc: a slice of a large circle whose centre lies
    // well below the component. Angles are measured clockwise from 12 o'clock.
    constexpr float halfAngle = 0.42f;               // radians either side of centre
    constexpr float bandThickness = 26.0f;
    const float cx = bounds.getCentreX();
    const float radius = (bounds.getWidth() * 0.5f - 70.0f) / std::sin (halfAngle);
    const float bandTop = bounds.getY() + 58.0f;     // outer edge of the band at the centre
    const float cy = bandTop + radius;
    const float bandRadius = radius - bandThickness * 0.5f;

    auto angleFor = [] (float lu) { return lu / kRangeLU * halfAngle; };
    auto pointAt = [cx, cy] (float angle, float r) { return juce::Point<float> (cx + r * std::sin (angle), cy - r * std::cos (angle)); };

    // Colour band, painted in thin slices of the shared colour function.
    constexpr int slices = 192;
    for (int i = 0; i < slices; ++i)
    {
        const float lu0 = -kRangeLU + 2.0f * kRangeLU * static_cast<float> (i) / slices;
        const float lu1 = -kRangeLU + 2.0f * kRangeLU * static_cast<float> (i + 1) / slices;
        juce::Path slice;
        slice.addCentredArc (cx, cy, bandRadius, bandRadius, 0.0f, angleFor (lu0) - 0.002f, angleFor (lu1) + 0.002f, true);
        g.setColour (theme::toColour (lufs::deltaToColour (0.5f * (lu0 + lu1))).withMultipliedBrightness (0.82f));
        g.strokePath (slice, juce::PathStrokeType (bandThickness));
    }

    // Ticks and labels above the band.
    for (int half = -16; half <= 16; ++half)
    {
        const float lu = static_cast<float> (half) * 0.5f;
        const bool major = (half % 2) == 0;
        const float angle = angleFor (lu);
        g.setColour (major ? theme::text : theme::dimText);
        g.drawLine (juce::Line<float> (pointAt (angle, radius + 3.0f), pointAt (angle, radius + (major ? 13.0f : 8.0f))),
                    major ? 1.5f : 1.0f);
        if (major)
        {
            const int whole = half / 2;
            const auto label = whole > 0 ? "+" + juce::String (whole) : juce::String (whole);
            const auto p = pointAt (angle, radius + 28.0f);
            g.setFont (theme::font (15.0f, whole == 0));
            g.drawText (label, juce::Rectangle<float> (40.0f, 18.0f).withCentre (p), juce::Justification::centred);
        }
    }

    // Captions under the band.
    const float innerRadius = radius - bandThickness;
    g.setFont (theme::font (13.0f, true));
    g.setColour (theme::toColour (lufs::kRed));
    g.drawText ("UNDER", juce::Rectangle<float> (80.0f, 18.0f).withCentre (pointAt (angleFor (-7.0f), innerRadius - 18.0f)), juce::Justification::centred);
    g.drawText ("OVER", juce::Rectangle<float> (80.0f, 18.0f).withCentre (pointAt (angleFor (7.0f), innerRadius - 18.0f)), juce::Justification::centred);
    g.setColour (theme::toColour (lufs::kGreen));
    g.drawText ("TARGET", juce::Rectangle<float> (80.0f, 18.0f).withCentre (pointAt (0.0f, innerRadius - 16.0f)), juce::Justification::centred);

    // Needle.
    const bool hasReading = ! std::isnan (delta_);
    const float needleAngle = (needlePosition (delta_) * 2.0f - 1.0f) * halfAngle;
    const juce::Line<float> needle (pointAt (needleAngle, radius + 6.0f), pointAt (needleAngle, innerRadius - 6.0f));
    if (hasReading)
    {
        g.setColour (juce::Colours::white.withAlpha (0.25f));
        g.drawLine (needle, 9.0f);
    }
    g.setColour (hasReading ? juce::Colours::white : theme::toColour (lufs::kGrey));
    g.drawLine (needle, 3.5f);

    // Numeric deviation under the arc.
    const auto readoutArea = juce::Rectangle<float> (260.0f, 44.0f).withCentre ({ cx, bounds.getBottom() - 38.0f });
    g.setFont (theme::font (36.0f, true));
    g.setColour (theme::toColour (lufs::deltaToColour (delta_)));
    g.drawText (hasReading ? formatDelta (delta_).fromFirstOccurrenceOf (" ", false, false) : juce::String ("--.- LU"),
                readoutArea, juce::Justification::centred);
}
