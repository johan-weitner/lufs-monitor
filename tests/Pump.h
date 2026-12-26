#pragma once
#include <functional>
#include <CoreFoundation/CoreFoundation.h>
#include <juce_events/juce_events.h>

namespace testsig {

/** Runs the message loop for a while. JUCE's own way to do this needs a build
    flag that would change the plugin under test. */
inline void pump (int milliseconds)
{
    const auto end = juce::Time::getMillisecondCounterHiRes() + milliseconds;
    do
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.005, true);
    while (juce::Time::getMillisecondCounterHiRes() < end);
}

/** Pumps until the condition holds; false on timeout. */
inline bool pumpUntil (const std::function<bool()>& condition, int timeoutMs)
{
    const auto end = juce::Time::getMillisecondCounterHiRes() + timeoutMs;
    while (! condition())
    {
        if (juce::Time::getMillisecondCounterHiRes() > end)
            return false;
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.005, true);
    }
    return true;
}

} // namespace testsig
