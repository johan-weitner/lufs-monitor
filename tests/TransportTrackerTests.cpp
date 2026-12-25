#include <catch2/catch_test_macros.hpp>
#include "TransportTracker.h"

using namespace lufs;
using A = TransportAction;

TEST_CASE("no transport info always measures")
{
    TransportTracker t;
    for (int i = 0; i < 5; ++i)
        CHECK(t.update (false, false, 0, 512) == A::Measure);
}

TEST_CASE("stopped transport pauses")
{
    TransportTracker t;
    CHECK(t.update (true, false, 0, 512) == A::Pause);
    CHECK(t.update (true, false, 0, 512) == A::Pause);
}

TEST_CASE("first play measures without reset")
{
    TransportTracker t;
    CHECK(t.update (true, false, 96000, 512) == A::Pause);
    CHECK(t.update (true, true, 0, 512) == A::Measure);
}

TEST_CASE("contiguous blocks keep measuring")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 512 * 20; pos += 512)
        CHECK(t.update (true, true, pos, 512) == A::Measure);
}

TEST_CASE("resume from the stop position continues")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 48000; pos += 480)
        t.update (true, true, pos, 480);
    CHECK(t.update (true, false, 48000, 480) == A::Pause);
    CHECK(t.update (true, false, 48000, 480) == A::Pause);
    CHECK(t.update (true, true, 48000, 480) == A::Measure);
}

TEST_CASE("starting from a new position resets")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 48000; pos += 480)
        t.update (true, true, pos, 480);
    t.update (true, false, 48000, 480);
    CHECK(t.update (true, false, 0, 480) == A::Pause);          // user locates while stopped
    CHECK(t.update (true, true, 0, 480) == A::ResetThenMeasure);
    CHECK(t.update (true, true, 480, 480) == A::Measure);
}

TEST_CASE("a loop jump during playback resets")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 96000; pos += 512)
        t.update (true, true, pos, 512);
    CHECK(t.update (true, true, 0, 512) == A::ResetThenMeasure);
    CHECK(t.update (true, true, 512, 512) == A::Measure);
}

TEST_CASE("an offline bounce with large contiguous blocks never resets")
{
    TransportTracker t;
    std::int64_t pos = 0;
    for (int i = 0; i < 10000; ++i, pos += 8192)
        REQUIRE(t.update (true, true, pos, 8192) == A::Measure);
}

TEST_CASE("forget() suppresses the next position comparison")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 48000; pos += 480)
        t.update (true, true, pos, 480);
    t.update (true, false, 48000, 480);
    t.forget();
    CHECK(t.update (true, true, 0, 480) == A::Measure);
}

TEST_CASE("varying block sizes are still contiguous")
{
    TransportTracker t;
    CHECK(t.update (true, true, 0, 512) == A::Measure);
    CHECK(t.update (true, true, 512, 37) == A::Measure);
    CHECK(t.update (true, true, 549, 1024) == A::Measure);
    CHECK(t.update (true, true, 1573, 512) == A::Measure);
}

TEST_CASE("a one-sample rounding wobble in the host position does not reset")
{
    TransportTracker t;
    CHECK(t.update (true, true, 0, 512) == A::Measure);
    CHECK(t.update (true, true, 513, 512) == A::Measure);
    CHECK(t.update (true, true, 1024, 512) == A::Measure);
}

TEST_CASE("transport info appearing after a spell without it does not reset")
{
    TransportTracker t;
    CHECK(t.update (false, false, 0, 512) == A::Measure);
    CHECK(t.update (true, true, 44100, 512) == A::Measure);
}

TEST_CASE("resume from a stop that landed inside the last block continues")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 48000; pos += 480)
        t.update (true, true, pos, 480);
    // The host stopped 300 samples into the last block (47520..48000) and parks the cursor there.
    CHECK(t.update (true, false, 47820, 480) == A::Pause);
    CHECK(t.update (true, true, 47820, 480) == A::Measure);
    CHECK(t.update (true, true, 48300, 480) == A::Measure);
}

TEST_CASE("resume from before the last block still resets")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 48000; pos += 480)
        t.update (true, true, pos, 480);
    t.update (true, false, 47000, 480);
    CHECK(t.update (true, true, 47000, 480) == A::ResetThenMeasure);
}

TEST_CASE("a small backwards jump during playback still resets")
{
    TransportTracker t;
    for (std::int64_t pos = 0; pos < 48000; pos += 480)
        t.update (true, true, pos, 480);
    CHECK(t.update (true, true, 47820, 480) == A::ResetThenMeasure);   // no stop in between: a real jump
}
