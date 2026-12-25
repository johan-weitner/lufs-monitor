#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include "MeterColour.h"

using namespace lufs;

TEST_CASE("colour is green within 1 LU")  { for (float d : {0.f, 1.f, -1.f, 0.5f}) CHECK(deltaToColour(d) == kGreen); }
TEST_CASE("colour is yellow at 2.5 LU")   { CHECK(deltaToColour(2.5f) == kYellow); CHECK(deltaToColour(-2.5f) == kYellow); }
TEST_CASE("colour is red from 4 LU")      { for (float d : {4.f, -4.f, 8.f, -30.f}) CHECK(deltaToColour(d) == kRed); }
TEST_CASE("colour blends between stops")  { auto c = deltaToColour(1.75f); CHECK(c.r > kGreen.r); CHECK(c.r < kYellow.r); }
TEST_CASE("colour is symmetric")          { CHECK(deltaToColour(3.1f) == deltaToColour(-3.1f)); }
TEST_CASE("NaN gives grey")               { CHECK(deltaToColour(std::nanf("")) == kGrey); }
