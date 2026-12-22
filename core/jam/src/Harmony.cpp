// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/Harmony.h"

#include <cmath>
#include <cstddef>
#include <cstdlib>

namespace aurora::jam
{
namespace
{
    constexpr std::array<int, 7> majorScale { 0, 2, 4, 5, 7, 9, 11 }, minorScale { 0, 2, 3, 5, 7, 8, 10 };

    int floorDivide (int a, int b) noexcept { return a >= 0 ? a / b : -((-a + b - 1) / b); }
    int wrap (int a, int b) noexcept        { return a - b * floorDivide (a, b); }
}

const std::array<int, 7>& Key::scale() const noexcept { return minor ? minorScale : majorScale; }

bool Key::contains (int note) const noexcept
{
    for (const auto s : scale())
        if (s == wrap (note - tonic, 12))
            return true;
    return false;
}

int Key::stepOf (int note) const noexcept
{
    const auto octave = floorDivide (note - tonic, 12), inside = wrap (note - tonic, 12);
    int best = 0;
    for (int i = 1; i < 7; ++i)
        if (std::abs (scale()[(std::size_t) i] - inside) < std::abs (scale()[(std::size_t) best] - inside))
            best = i;
    return octave * 7 + best;
}

int Key::noteAt (int step) const noexcept
{
    return tonic + 12 * floorDivide (step, 7) + scale()[(std::size_t) wrap (step, 7)];
}

int Key::nearest (float height) const noexcept
{
    const auto middle = (int) std::floor (height);
    int best = middle;
    float distance = 1000.0f;
    for (int n = middle - 2; n <= middle + 3; ++n)
        if (const auto d = std::abs ((float) n - height); contains (n) && d < distance)
        {
            distance = d;
            best = n;
        }
    return best;
}

std::array<int, 3> Key::chord (int degree) const noexcept
{
    const auto base = 48 + tonic - (tonic > 6 ? 12 : 0);
    std::array<int, 3> notes {};
    for (int i = 0; i < 3; ++i)
    {
        const auto step = degree - 1 + 2 * i;
        const auto n = base + 12 * floorDivide (step, 7) + scale()[(std::size_t) wrap (step, 7)];
        notes[(std::size_t) i] = n > 62 ? n - 12 : n;
    }
    return notes;
}

int Key::root (int degree) const noexcept
{
    auto n = 36 + tonic + scale()[(std::size_t) wrap (degree - 1, 7)];
    while (n > 43) n -= 12;
    while (n < 31) n += 12;
    return n;
}

int Key::loopDegree (int bar) const noexcept
{
    static constexpr std::array<int, 4> inMajor { 1, 5, 6, 4 }, inMinor { 1, 6, 3, 7 };
    return (minor ? inMinor : inMajor)[(std::size_t) wrap (bar, 4)];
}
} // namespace aurora::jam
