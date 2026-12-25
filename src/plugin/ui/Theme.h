#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "MeterColour.h"

namespace theme {

inline const juce::Colour background   { 0xff23272e };
inline const juce::Colour header       { 0xff2b3038 };
inline const juce::Colour panel        { 0xff15181d };
inline const juce::Colour panelOutline { 0xff363c46 };
inline const juce::Colour grid         { 0xff2a2f37 };
inline const juce::Colour text         { 0xffe6e9ee };
inline const juce::Colour dimText      { 0xff98a1ad };
inline const juce::Colour control      { 0xff3a404a };

inline juce::Colour toColour (lufs::Rgb c) { return juce::Colour (c.r, c.g, c.b); }

inline juce::Font font (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

inline juce::String delta() { return juce::String::fromUTF8 ("\xce\x94"); }   // Greek capital delta

} // namespace theme
