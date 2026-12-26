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

/** Renders the recording through `processor` with `parameter` at
    `normalisedValue` and returns the integrated loudness of the result.

    Re-prepares the processor first, so every call starts from the same state,
    and skips its latency, so exactly the recording's length is measured.
    Checks shouldCancel once per block. Runs on any thread, as long as nothing
    else uses the processor meanwhile. */
RenderResult renderLoudness (juce::AudioProcessor& processor,
                             juce::AudioProcessorParameter& parameter,
                             float normalisedValue,
                             const CaptureBuffer& capture,
                             int blockSize,
                             const std::function<bool()>& shouldCancel);

} // namespace lufs
