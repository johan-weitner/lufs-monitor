#include "TargetSearch.h"
#include <algorithm>
#include <cmath>

namespace lufs {

namespace {
constexpr double kSilenceLufs = -100.0;
constexpr double kNarrowestBracket = 1.0e-4;
constexpr double kStepEpsilon = 1.0e-4;     // of a step; ranges come from floats

struct Steps { double first, last; };

/** The outermost steps inside the range. */
Steps stepsInRange (const SearchConfig& config) noexcept
{
    const double top = config.numSteps - 1;
    return { std::ceil (config.lo * top - kStepEpsilon), std::floor (config.hi * top + kStepEpsilon) };
}
}

bool TargetSearch::hasValueInRange (const SearchConfig& config) noexcept
{
    if (config.numSteps < 2)
        return true;
    const auto steps = stepsInRange (config);
    return steps.first <= steps.last;
}

TargetSearch::TargetSearch (const SearchConfig& config) : config_ (config)
{
    a_ = config.lo;
    b_ = config.hi;

    if (config.numSteps >= 2)
    {
        if (! hasValueInRange (config))
        {
            status_ = SearchStatus::OutOfRange;
            return;
        }
        // Snap inwards so no try falls outside the range.
        const auto steps = stepsInRange (config);
        a_ = steps.first / (config.numSteps - 1);
        b_ = steps.last / (config.numSteps - 1);
    }

    next_ = bestValue_ = a_;
}

void TargetSearch::report (double lufs) noexcept
{
    if (status_ != SearchStatus::NeedsTry)
        return;

    if (std::isnan (lufs))
        lufs = kSilenceLufs;

    ++tries_;
    const double error = lufs - config_.target;

    if (tries_ == 1 || std::abs (error) < std::abs (bestLufs_ - config_.target))
    {
        bestValue_ = next_;
        bestLufs_ = lufs;
    }

    if (tries_ == 1)
    {
        lufsAtLo_ = lufs;
        errorA_ = error;
    }
    else if (tries_ == 2)
    {
        lufsAtHi_ = lufs;
        errorB_ = error;
    }

    if (std::abs (error) <= config_.tolerance)
    {
        status_ = SearchStatus::Done;
        return;
    }

    if (tries_ >= config_.maxTries || (tries_ == 1 && a_ >= b_)
        || (tries_ == 2 && (errorA_ < 0) == (errorB_ < 0)))
    {
        status_ = SearchStatus::OutOfRange;
        return;
    }

    if (tries_ == 1)
    {
        next_ = b_;
        return;
    }

    if (tries_ > 2)
    {
        const bool replaceA = (error < 0) == (errorA_ < 0);
        const int side = replaceA ? -1 : 1;
        triesOnOneSide_ = side == lastReplaced_ ? triesOnOneSide_ + 1 : 1;
        lastReplaced_ = side;

        // Shrink the far end's error so it does not stick there (Anderson-Bjorck):
        // by how much the near end just improved, or by half if it did not.
        double& nearError = replaceA ? errorA_ : errorB_;
        double& farError  = replaceA ? errorB_ : errorA_;
        const double improvement = 1.0 - error / nearError;
        if (triesOnOneSide_ > 1)
            farError *= improvement > 0.0 ? improvement : 0.5;

        nearError = error;
        (replaceA ? a_ : b_) = next_;
    }

    chooseNext();
}

void TargetSearch::chooseNext() noexcept
{
    const double width = b_ - a_;
    double x = a_ + width * (errorA_ / (errorA_ - errorB_));

    if (triesOnOneSide_ >= 3 || ! (x > a_ && x < b_))
        x = a_ + 0.5 * width;

    if (config_.numSteps >= 2)
    {
        const double last = config_.numSteps - 1;
        const double stepA = std::round (a_ * last), stepB = std::round (b_ * last);
        if (stepB - stepA < 1.5)    // no untried step left in between
        {
            status_ = SearchStatus::OutOfRange;
            return;
        }
        next_ = std::clamp (std::round (x * last), stepA + 1, stepB - 1) / last;
        return;
    }

    if (width < kNarrowestBracket)
    {
        status_ = SearchStatus::OutOfRange;
        return;
    }

    next_ = x;
}

} // namespace lufs
