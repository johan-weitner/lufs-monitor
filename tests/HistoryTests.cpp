#include <catch2/catch_test_macros.hpp>
#include "History.h"

using lufs::History;

TEST_CASE("history stores pushed values in order")
{
    History<8> h;
    CHECK(h.size() == 0);
    CHECK(h.stride() == 1);
    for (int i = 0; i < 5; ++i) h.push (static_cast<float> (i));
    REQUIRE(h.size() == 5);
    for (int i = 0; i < 5; ++i) CHECK(h.at (i) == static_cast<float> (i));
}

TEST_CASE("history decimates when full")
{
    History<8> h;
    for (int i = 0; i <= 8; ++i) h.push (static_cast<float> (i));
    REQUIRE(h.size() == 5);
    CHECK(h.stride() == 2);
    for (int i = 0; i < 5; ++i) CHECK(h.at (i) == static_cast<float> (2 * i));
}

TEST_CASE("after decimation only every stride-th push is stored")
{
    History<8> h;
    for (int i = 0; i <= 12; ++i) h.push (static_cast<float> (i));
    REQUIRE(h.size() == 7);
    for (int i = 0; i < 7; ++i) CHECK(h.at (i) == static_cast<float> (2 * i));
}

TEST_CASE("history survives many decimations without overflowing")
{
    History<8> h;
    for (int i = 0; i < 100000; ++i) h.push (static_cast<float> (i));
    CHECK(h.size() <= 8);
    CHECK(h.size() >= 4);
    CHECK(h.at (0) == 0.0f);
    CHECK(h.at (1) == static_cast<float> (h.stride()));
}

TEST_CASE("clear empties and bumps generation")
{
    History<8> h;
    for (int i = 0; i <= 8; ++i) h.push (1.0f);
    const auto gen = h.generation();
    h.clear();
    CHECK(h.size() == 0);
    CHECK(h.stride() == 1);
    CHECK(h.generation() == gen + 1);
}

TEST_CASE("out-of-range reads return NaN instead of reading past the buffer")
{
    History<8> h;
    h.push (1.0f);
    CHECK(h.at (0) == 1.0f);
    CHECK(h.at (-1) != h.at (-1));
    CHECK(h.at (8) != h.at (8));
}
