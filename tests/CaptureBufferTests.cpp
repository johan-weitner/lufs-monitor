#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <vector>
#include "CaptureBuffer.h"

using namespace lufs;

namespace {
/** Writes `frames` frames of a ramp continuing at `from` (right = -left) in blocks; returns frames accepted. */
int writeRamp (CaptureBuffer& b, int from, int frames, int block = 333)
{
    int written = 0;
    for (int pos = 0; pos < frames; pos += block)
    {
        const int n = std::min (block, frames - pos);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        for (int i = 0; i < n; ++i) { l[(size_t) i] = (float) (from + pos + i); r[(size_t) i] = -l[(size_t) i]; }
        const float* ch[] { l.data(), r.data() };
        written += b.write (ch, 2, n);
    }
    return written;
}

bool holdsRamp (const CaptureBuffer& b, int start, int frames)
{
    std::vector<float> l ((size_t) frames), r ((size_t) frames);
    float* ch[] { l.data(), r.data() };
    b.read (start, ch, frames);
    for (int i = 0; i < frames; ++i)
        if (l[(size_t) i] != (float) (start + i) || r[(size_t) i] != -(float) (start + i))
            return false;
    return true;
}
}

TEST_CASE("capture: round trip across chunk boundaries")
{
    CaptureBuffer b;
    b.configure (48000, 2, 10000, 1000);
    REQUIRE(b.ensureHeadroom (10000));
    CHECK(writeRamp (b, 0, 10000) == 10000);
    CHECK(b.length() == 10000);
    CHECK(holdsRamp (b, 0, 10000));
    CHECK(holdsRamp (b, 990, 2345));
}

TEST_CASE("capture: write stops at maxFrames and reports full")
{
    CaptureBuffer b;
    b.configure (48000, 2, 10000, 1000);
    REQUIRE(b.ensureHeadroom (50000));
    CHECK(writeRamp (b, 0, 12000) == 10000);
    CHECK(b.isFull());
    CHECK_FALSE(b.overran());
}

TEST_CASE("capture: write without headroom is cut short and flags overrun")
{
    CaptureBuffer b;
    b.configure (48000, 2, 10000, 1000);
    REQUIRE(b.ensureHeadroom (1500));
    CHECK(writeRamp (b, 0, 2500) == 2000);
    CHECK(b.overran());
    CHECK_FALSE(b.isFull());
}

TEST_CASE("capture: ensureHeadroom tops up ahead of the write position")
{
    CaptureBuffer b;
    b.configure (48000, 2, 10000, 1000);
    REQUIRE(b.ensureHeadroom (1500));
    REQUIRE(writeRamp (b, 0, 2000) == 2000);
    REQUIRE(b.ensureHeadroom (1500));
    CHECK(writeRamp (b, 2000, 1000) == 1000);
    CHECK(holdsRamp (b, 0, 3000));
}

TEST_CASE("capture: clear keeps chunks and resets length and overrun")
{
    CaptureBuffer b;
    b.configure (48000, 2, 10000, 1000);
    REQUIRE(b.ensureHeadroom (1000));
    writeRamp (b, 0, 1500);
    REQUIRE(b.overran());
    b.clear();
    CHECK(b.length() == 0);
    CHECK_FALSE(b.overran());
    CHECK(writeRamp (b, 0, 500) == 500);
}

TEST_CASE("capture: mono source into stereo buffer duplicates the channel")
{
    CaptureBuffer b;
    b.configure (48000, 2, 100, 100);
    REQUIRE(b.ensureHeadroom (100));
    const float mono[] { 1, 2, 3 };
    const float* ch[] { mono };
    REQUIRE(b.write (ch, 1, 3) == 3);
    float l[3] {}, r[3] {};
    float* out[] { l, r };
    b.read (0, out, 3);
    CHECK(std::equal (l, l + 3, mono));
    CHECK(std::equal (r, r + 3, mono));
}

TEST_CASE("capture: configure discards previous content and format")
{
    CaptureBuffer b;
    b.configure (48000, 2, 10000, 1000);
    REQUIRE(b.ensureHeadroom (1000));
    writeRamp (b, 0, 500);
    b.configure (96000, 1, 10000, 1000);
    CHECK(b.length() == 0);
    CHECK(b.sampleRate() == 96000);
    CHECK(b.numChannels() == 1);
    CHECK(writeRamp (b, 0, 10) == 0);   // chunks were freed
}
