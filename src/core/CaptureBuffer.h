#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace lufs {

/** Records audio from a real-time thread into chunks that a non-real-time
    thread allocates ahead of the write position.

    One writer, one non-real-time owner. configure(), clear() and read() must
    not overlap a write(); ensureHeadroom() may. */
class CaptureBuffer
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kMaxChunks = 256;

    /** Non-RT. Frees everything and sets the format. */
    void configure (double sampleRate, int numChannels, std::int64_t maxFrames, int chunkFrames);

    /** Non-RT. Allocates until at least headroomFrames are writable beyond the
        current length, or maxFrames is covered. False if allocation failed. */
    bool ensureHeadroom (std::int64_t headroomFrames);

    /** RT. Appends; returns frames written (fewer when headroom or maxFrames
        ran out). A mono source fills both channels of a stereo buffer. */
    int write (const float* const* channels, int numChannels, int numFrames) noexcept;

    std::int64_t length() const noexcept  { return length_.load (std::memory_order_acquire); }
    bool isFull() const noexcept          { return length() >= maxFrames_; }
    bool overran() const noexcept         { return overran_.load (std::memory_order_acquire); }
    double sampleRate() const noexcept    { return sampleRate_; }
    int numChannels() const noexcept      { return numChannels_; }

    /** Non-RT. Copies [start, start + numFrames), which must lie within length(). */
    void read (std::int64_t start, float* const* dest, int numFrames) const noexcept;

    /** Non-RT. Length back to zero; keeps chunks and format. */
    void clear() noexcept;

private:
    double sampleRate_ = 48000.0;
    int numChannels_ = 2;
    int chunkFrames_ = 1;
    std::int64_t maxFrames_ = 0;

    std::array<std::unique_ptr<float[]>, kMaxChunks> chunks_;   // channels one after the other
    std::atomic<int> numChunks_ { 0 };                          // publishes chunks_ to the writer
    std::atomic<std::int64_t> length_ { 0 };
    std::atomic<bool> overran_ { false };
};

} // namespace lufs
