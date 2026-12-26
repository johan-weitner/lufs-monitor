#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <vector>
#include "TargetSearch.h"

using namespace lufs;
using Catch::Approx;

namespace {
struct Run
{
    TargetSearch search;
    std::vector<std::pair<double, double>> tried;   // value, lufs
};

Run run (const SearchConfig& config, const std::function<double (double)>& f)
{
    Run r { TargetSearch (config), {} };
    while (r.search.status() == SearchStatus::NeedsTry && r.tried.size() < 100)
    {
        const double v = r.search.nextValue();
        const double l = f (v);
        r.tried.emplace_back (v, l);
        r.search.report (l);
    }
    return r;
}

SearchConfig config (double target, double lo = 0.0, double hi = 1.0, int steps = 0)
{
    SearchConfig c {};
    c.target = target; c.lo = lo; c.hi = hi; c.numSteps = steps;
    return c;
}

double wavy (double x) { return -30.0 + 24.0 * x + 3.0 * std::sin (40.0 * x); }
}

TEST_CASE("search: rising linear curve lands within tolerance")
{
    const auto r = run (config (-14), [] (double x) { return -30 + 24 * x; });
    CHECK(r.search.status() == SearchStatus::Done);
    CHECK(std::abs (r.search.bestLufs() + 14) <= 0.1);
    CHECK(r.search.bestValue() == Approx (0.6667).margin (0.005));
    CHECK(r.search.triesUsed() <= 4);
}

TEST_CASE("search: falling curve works (louder is down)")
{
    const auto r = run (config (-14), [] (double x) { return -6 - 24 * x; });
    CHECK(r.search.status() == SearchStatus::Done);
    CHECK(r.search.bestValue() == Approx (0.3333).margin (0.005));
}

TEST_CASE("search: limiter-shaped curve converges in at most 8 tries")
{
    const auto r = run (config (-10), [] (double x) { return -8 - 22 * std::exp (-4 * x); });
    CHECK(r.search.status() == SearchStatus::Done);
    CHECK(r.search.triesUsed() <= 8);
}

TEST_CASE("search: target above the reachable range stops at the top")
{
    const auto r = run (config (-14), [] (double x) { return -30 + 10 * x; });
    CHECK(r.search.status() == SearchStatus::OutOfRange);
    CHECK(r.search.bestValue() == 1.0);
    CHECK(r.search.triesUsed() == 2);
}

TEST_CASE("search: target below the reachable range stops at the bottom")
{
    const auto r = run (config (-14), [] (double x) { return -12 + 10 * x; });
    CHECK(r.search.status() == SearchStatus::OutOfRange);
    CHECK(r.search.bestValue() == 0.0);
    CHECK(r.search.triesUsed() == 2);
}

TEST_CASE("search: sub-range is respected")
{
    const auto r = run (config (-14, 0.25, 0.5), [] (double x) { return -30 + 24 * x; });
    CHECK(r.search.status() == SearchStatus::OutOfRange);
    CHECK(r.search.bestValue() == 0.5);
    for (const auto& [v, l] : r.tried)
        CHECK((v >= 0.25 && v <= 0.5));
}

TEST_CASE("search: stepped parameter only tries real steps and picks the nearest")
{
    const auto r = run (config (-14, 0, 1, 11), [] (double x) { return -30 + 24 * x; });
    for (const auto& [v, l] : r.tried)
        CHECK(std::abs (v * 10 - std::round (v * 10)) < 1e-9);
    CHECK(r.search.status() == SearchStatus::OutOfRange);
    CHECK(r.search.bestValue() == Approx (0.7));
}

TEST_CASE("search: stepped sub-range never leaves the range")
{
    const auto r = run (config (-14, 0.24, 0.57, 11), [] (double x) { return -30 + 24 * x; });
    REQUIRE(! r.tried.empty());
    for (const auto& [v, l] : r.tried)
        CHECK((v >= 0.24 && v <= 0.57));
    CHECK(r.search.bestValue() == Approx (0.5));
}

TEST_CASE("search: a range without a legal step is never searched")
{
    CHECK_FALSE(TargetSearch::hasValueInRange (config (-14, 0.21, 0.24, 11)));
    const TargetSearch search (config (-14, 0.21, 0.24, 11));
    CHECK(search.status() == SearchStatus::OutOfRange);
    CHECK(search.triesUsed() == 0);

    CHECK(TargetSearch::hasValueInRange (config (-14, 0.21, 0.24)));                // continuous
    CHECK(TargetSearch::hasValueInRange (config (-14, 0.2f, 0.2001f, 11)));        // a step at the edge, from a float
}

TEST_CASE("search: wavy curve never exceeds maxTries and returns the closest try")
{
    const auto r = run (config (-14), wavy);
    CHECK(r.search.triesUsed() <= 10);
    CHECK(r.search.status() != SearchStatus::NeedsTry);
    double closest = 1e9;
    for (const auto& [v, l] : r.tried)
        closest = std::min (closest, std::abs (l + 14));
    CHECK(std::abs (r.search.bestLufs() + 14) == Approx (closest));
}

TEST_CASE("search: a jump in the curve still ends within maxTries")
{
    const auto r = run (config (-14), [] (double x) { return x < 0.4321 ? -20.0 : -10.0; });
    CHECK(r.search.status() == SearchStatus::OutOfRange);
    CHECK(r.search.triesUsed() <= 10);
}

TEST_CASE("search: first try on target finishes after one try")
{
    const auto r = run (config (-14), [] (double) { return -14.0; });
    CHECK(r.search.status() == SearchStatus::Done);
    CHECK(r.search.triesUsed() == 1);
}

TEST_CASE("search: a silent end counts as very quiet")
{
    const auto r = run (config (-14), [] (double x) { return x < 0.1 ? std::numeric_limits<double>::quiet_NaN() : -30 + 24 * x; });
    CHECK(r.search.status() == SearchStatus::Done);
    CHECK(std::abs (r.search.bestLufs() + 14) <= 0.1);
}

TEST_CASE("search: reports the loudness at both ends once tried")
{
    TargetSearch s (config (-14));
    CHECK(std::isnan (s.lufsAtLo()));
    CHECK(std::isnan (s.lufsAtHi()));
    s.report (-30);
    s.report (-6);
    CHECK(s.lufsAtLo() == -30.0);
    CHECK(s.lufsAtHi() == -6.0);
    CHECK(s.status() == SearchStatus::NeedsTry);
}
