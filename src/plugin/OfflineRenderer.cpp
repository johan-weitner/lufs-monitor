#include "OfflineRenderer.h"
#include <limits>
#include "LoudnessMeter.h"

namespace lufs {

void prepareForRender (juce::AudioProcessor& processor, double sampleRate, int blockSize)
{
    processor.releaseResources();
    processor.prepareToPlay (sampleRate, blockSize);
}

RenderResult renderLoudness (juce::AudioProcessor& processor,
                             juce::AudioProcessorParameter& parameter,
                             float normalisedValue,
                             const CaptureBuffer& capture,
                             int blockSize,
                             const std::function<bool()>& shouldCancel)
{
    const juce::ScopedNoDenormals noDenormals;

    parameter.setValue (normalisedValue);

    const int channels = capture.numChannels();
    LoudnessMeter meter;
    meter.prepare (capture.sampleRate(), channels);

    juce::AudioBuffer<float> buffer (juce::jmax (channels, processor.getTotalNumInputChannels(),
                                                 processor.getTotalNumOutputChannels()), blockSize);
    juce::MidiBuffer midi;

    const std::int64_t length = capture.length();
    std::int64_t readPosition = 0, measured = 0;
    int latencyLeft = processor.getLatencySamples();

    while (measured < length)
    {
        if (shouldCancel())
            return { std::numeric_limits<float>::quiet_NaN(), true };

        buffer.clear();     // past the end of the recording, silence flushes the latency
        const int toRead = (int) juce::jlimit<std::int64_t> (0, blockSize, length - readPosition);
        if (toRead > 0)
            capture.read (readPosition, buffer.getArrayOfWritePointers(), toRead);
        readPosition += toRead;

        midi.clear();
        processor.processBlock (buffer, midi);

        const int skip = juce::jmin (latencyLeft, blockSize);
        latencyLeft -= skip;
        const int toMeasure = (int) juce::jmin<std::int64_t> (blockSize - skip, length - measured);
        if (toMeasure > 0)
        {
            const float* output[CaptureBuffer::kMaxChannels] {};
            for (int c = 0; c < channels; ++c)
                output[c] = buffer.getReadPointer (c, skip);
            meter.process (output, channels, toMeasure);
            measured += toMeasure;
        }
    }

    return { meter.integratedLufs(), false };
}

} // namespace lufs
