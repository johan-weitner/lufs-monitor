#pragma once
#include <cstdint>

namespace lufs {

struct Rgb
{
    std::uint8_t r, g, b;
    bool operator== (const Rgb&) const = default;
};

inline constexpr Rgb kGreen  { 0x3D, 0xDC, 0x84 };
inline constexpr Rgb kYellow { 0xF5, 0xC5, 0x42 };
inline constexpr Rgb kRed    { 0xE5, 0x48, 0x4D };
inline constexpr Rgb kGrey   { 0x6B, 0x72, 0x80 };

/** Colour for a deviation from target in LU: green within 1, yellow at 2.5,
    red from 4, blended in between. NaN (no reading) gives grey. */
Rgb deltaToColour (float deltaLU);

} // namespace lufs
