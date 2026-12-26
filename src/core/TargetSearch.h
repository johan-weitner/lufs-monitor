#pragma once
#include <limits>

namespace lufs {

struct SearchConfig
{
    double target = -14.0;      // LUFS
    double lo = 0.0, hi = 1.0;  // normalised parameter range, 0 <= lo < hi <= 1
    int    numSteps = 0;        // 0 = continuous; N >= 2 = values are k/(N-1)
    double tolerance = 0.1;     // LU
    int    maxTries = 10;
};

enum class SearchStatus { NeedsTry, Done, OutOfRange };

/** Finds the control value that gives a target loudness, one try at a time:
    render nextValue(), report() what it measured, repeat while NeedsTry.

    Tries both ends of the range first, then narrows the bracket between them
    (false position, Anderson-Bjorck variant, with bisection as a safeguard). Works
    whether louder is up or down. If the target is not reachable, or the tries
    run out, it ends OutOfRange and the closest try is the result. */
class TargetSearch
{
public:
    explicit TargetSearch (const SearchConfig&);

    /** False if a stepped control has no step inside the range. A search over
        such a range ends OutOfRange without a single try. */
    static bool hasValueInRange (const SearchConfig&) noexcept;

    SearchStatus status() const noexcept  { return status_; }
    double nextValue() const noexcept     { return next_; }        // valid while NeedsTry
    /** Loudness measured at nextValue(). NaN (silence) counts as very quiet. */
    void report (double lufs) noexcept;

    int triesUsed() const noexcept        { return tries_; }
    double bestValue() const noexcept     { return bestValue_; }   // always a value that was tried
    double bestLufs() const noexcept      { return bestLufs_; }
    double lufsAtLo() const noexcept      { return lufsAtLo_; }    // NaN until tried
    double lufsAtHi() const noexcept      { return lufsAtHi_; }

private:
    void chooseNext() noexcept;

    SearchConfig config_;
    SearchStatus status_ = SearchStatus::NeedsTry;
    double next_ = 0.0;
    int tries_ = 0;

    static constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    double bestValue_ = 0.0, bestLufs_ = kNaN;
    double lufsAtLo_ = kNaN, lufsAtHi_ = kNaN;

    // Bracket: a_ < b_, with the errors (lufs - target) at each end, of opposite sign.
    double a_ = 0.0, b_ = 1.0, errorA_ = 0.0, errorB_ = 0.0;
    int lastReplaced_ = 0;      // -1 = a_, +1 = b_
    int triesOnOneSide_ = 0;
};

} // namespace lufs
