#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>

namespace lufs {

/** Fixed-capacity record of a value over time for one writer (the audio
    thread) and one reader (the UI).

    When full it keeps every second point and from then on stores only every
    second push, and so on, so it never stops recording. Each point then
    spans stride() pushes. A reader may see a momentarily inconsistent picture
    while a decimation is in progress; that is acceptable for a graph. */
template <int Capacity>
class History
{
public:
    void clear() noexcept
    {
        size_.store (0, std::memory_order_relaxed);
        stride_.store (1, std::memory_order_relaxed);
        pushCount_ = 0;
        generation_.fetch_add (1, std::memory_order_relaxed);
    }

    void push (float value) noexcept
    {
        const int stride = stride_.load (std::memory_order_relaxed);
        const bool keep = (pushCount_ % static_cast<std::uint64_t> (stride)) == 0;
        ++pushCount_;
        if (! keep)
            return;

        int size = size_.load (std::memory_order_relaxed);
        if (size == Capacity)
        {
            for (int i = 0; i < Capacity / 2; ++i)
                values_[static_cast<size_t> (i)].store (values_[static_cast<size_t> (2 * i)].load (std::memory_order_relaxed),
                                                        std::memory_order_relaxed);
            size = Capacity / 2;
            stride_.store (stride * 2, std::memory_order_relaxed);
            // This push is at an even multiple of the old stride; keep it only
            // if it also lands on the new, doubled stride.
            if (((pushCount_ - 1) % static_cast<std::uint64_t> (stride * 2)) != 0)
            {
                size_.store (size, std::memory_order_relaxed);
                return;
            }
        }
        values_[static_cast<size_t> (size)].store (value, std::memory_order_relaxed);
        size_.store (size + 1, std::memory_order_release);
    }

    int size() const noexcept   { return size_.load (std::memory_order_acquire); }
    int stride() const noexcept { return stride_.load (std::memory_order_relaxed); }
    std::uint32_t generation() const noexcept { return generation_.load (std::memory_order_relaxed); }

    float at (int i) const noexcept
    {
        if (i < 0 || i >= Capacity)
            return std::numeric_limits<float>::quiet_NaN();
        return values_[static_cast<size_t> (i)].load (std::memory_order_relaxed);
    }

private:
    std::array<std::atomic<float>, Capacity> values_ {};
    std::atomic<int> size_ { 0 };
    std::atomic<int> stride_ { 1 };
    std::atomic<std::uint32_t> generation_ { 0 };
    std::uint64_t pushCount_ = 0;   // writer only
};

} // namespace lufs
