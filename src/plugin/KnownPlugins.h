#pragma once
#include <juce_core/juce_core.h>

namespace lufs {

/** A limiter whose loudness control is known, so it can be chosen for the user. */
struct KnownPlugin
{
    const char* plugin;     // exact plugin name
    const char* control;    // exact parameter name, which can differ from the label on the knob
    const char* hint;       // the usual reason this control does not raise the loudness
};

inline const KnownPlugin* findKnownPlugin (const juce::String& pluginName)
{
    static constexpr KnownPlugin known[] {
        { "Master Plan 2", "Loud", "is Legacy on?" },       // Legacy mode uses "mp1_Loud" instead
        { "Limit Pro",     "Gain", "is Gain Match on?" },   // the knob says "Limiter Gain"
    };

    for (const auto& k : known)
        if (pluginName == k.plugin)
            return &k;
    return nullptr;
}

} // namespace lufs
