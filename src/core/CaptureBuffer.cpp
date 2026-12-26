#include "CaptureBuffer.h"
#include <algorithm>
#include <new>

namespace lufs {

void CaptureBuffer::configure (double sampleRate, int numChannels, std::int64_t maxFrames, int chunkFrames)
{
    numChunks_.store (0, std::memory_order_release);
    for (auto& chunk : chunks_)
        chunk.reset();

    sampleRate_ = sampleRate;
    numChannels_ = std::clamp (numChannels, 1, kMaxChannels);
    chunkFrames_ = std::max (1, chunkFrames);
    maxFrames_ = std::clamp<std::int64_t> (maxFrames, 0, std::int64_t (kMaxChunks) * chunkFrames_);
    clear();
}

bool CaptureBuffer::ensureHeadroom (std::int64_t headroomFrames)
{
    const std::int64_t wanted = std::min (length() + headroomFrames, maxFrames_);

    for (int n = numChunks_.load (std::memory_order_relaxed); std::int64_t (n) * chunkFrames_ < wanted; ++n)
    {
        // Zero-filling also touches the pages, so the audio thread never faults them in.
        chunks_[(size_t) n].reset (new (std::nothrow) float[(size_t) chunkFrames_ * (size_t) numChannels_]());
        if (chunks_[(size_t) n] == nullptr)
            return false;
        numChunks_.store (n + 1, std::memory_order_release);
    }
    return true;
}

int CaptureBuffer::write (const float* const* channels, int numChannels, int numFrames) noexcept
{
    if (numChannels < 1 || numFrames < 1)
        return 0;

    const std::int64_t start = length_.load (std::memory_order_relaxed);
    const std::int64_t allocated = std::int64_t (numChunks_.load (std::memory_order_acquire)) * chunkFrames_;
    const std::int64_t wanted = std::min<std::int64_t> (numFrames, maxFrames_ - start);
    const int total = (int) std::max<std::int64_t> (0, std::min (wanted, allocated - start));

    for (int done = 0; done < total;)
    {
        const std::int64_t position = start + done;
        const int offset = (int) (position % chunkFrames_);
        const int n = std::min (total - done, chunkFrames_ - offset);
        float* const chunk = chunks_[(size_t) (position / chunkFrames_)].get();

        for (int c = 0; c < numChannels_; ++c)
        {
            const float* source = channels[std::min (c, numChannels - 1)] + done;
            std::copy_n (source, n, chunk + (std::int64_t) c * chunkFrames_ + offset);
        }
        done += n;
    }

    if (total < wanted)
        overran_.store (true, std::memory_order_release);
    length_.store (start + total, std::memory_order_release);
    return total;
}

void CaptureBuffer::read (std::int64_t start, float* const* dest, int numFrames) const noexcept
{
    for (int done = 0; done < numFrames;)
    {
        const std::int64_t position = start + done;
        const int offset = (int) (position % chunkFrames_);
        const int n = std::min (numFrames - done, chunkFrames_ - offset);
        const float* const chunk = chunks_[(size_t) (position / chunkFrames_)].get();

        for (int c = 0; c < numChannels_; ++c)
            std::copy_n (chunk + (std::int64_t) c * chunkFrames_ + offset, n, dest[c] + done);
        done += n;
    }
}

void CaptureBuffer::clear() noexcept
{
    length_.store (0, std::memory_order_release);
    overran_.store (false, std::memory_order_release);
}

} // namespace lufs
