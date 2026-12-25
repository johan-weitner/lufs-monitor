#include "MeterColour.h"
#include <cmath>

namespace lufs {

namespace {
std::uint8_t mix (std::uint8_t a, std::uint8_t b, float t)
{
    return static_cast<std::uint8_t> (std::lround (a + (b - a) * t));
}

Rgb blend (Rgb a, Rgb b, float t)
{
    return { mix (a.r, b.r, t), mix (a.g, b.g, t), mix (a.b, b.b, t) };
}
} // namespace

Rgb deltaToColour (float deltaLU)
{
    constexpr float greenEdge = 1.0f, yellowAt = 2.5f, redEdge = 4.0f;

    if (std::isnan (deltaLU)) return kGrey;
    const float d = std::fabs (deltaLU);
    if (d <= greenEdge) return kGreen;
    if (d >= redEdge)   return kRed;
    if (d <= yellowAt)  return blend (kGreen, kYellow, (d - greenEdge) / (yellowAt - greenEdge));
    return blend (kYellow, kRed, (d - yellowAt) / (redEdge - yellowAt));
}

} // namespace lufs
