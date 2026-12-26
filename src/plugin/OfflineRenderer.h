#pragma once
#include <functional>
#include <juce_audio_processors/juce_audio_processors.h>
#include "CaptureBuffer.h"

namespace lufs {

struct RenderResult
{
    float lufs;         // NaN if the result is silent
    bool cancelled;
};

/** Clears whatever the processor remembers of earlier audio. For a hosted plugin
    call this on the message thread: elsewhere it waits for the message thread,
    which deadlocks if that is waiting for the caller. */
void prepareForRender (juce::AudioProcessor& processor, double sampleRate, int blockSize);

/** Renders the recording through `processor` with `parameter` at
    `normalisedValue` and returns the integrated loudness of the result.

    The processor must have been through prepareForRender() since its last use,
    so that every render starts from the same state. Its latency is skipped, so
    exactly the recording's length is measured. Checks shouldCancel once per
    block. Runs on any thread, as long as nothing else uses the processor. */
RenderResult renderLoudness (juce::AudioProcessor& processor,
                             juce::AudioProcessorParameter& parameter,
                             float normalisedValue,
                             const CaptureBuffer& capture,
                             int blockSize,
                             const std::function<bool()>& shouldCancel);

} // namespace lufs
