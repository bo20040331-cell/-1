// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/GuestLink.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace aurora::jam
{
namespace { constexpr double longestBeats = 16.0; }

void GuestLink::setInvited (bool shouldBe) noexcept
{
    if (shouldBe && ! isInvited())
        while (yours.pop()) {}   // what was played before is nobody's business
    invited.store (shouldBe, std::memory_order_relaxed);
}

bool GuestLink::answer (const Phrase& p) noexcept
{
    return isInvited() && ! p.empty() && answers.push (p);
}

std::optional<Phrase> GuestLink::takeAnswer() noexcept
{
    std::optional<Phrase> newest;
    while (auto p = answers.pop())
        newest = p;
    return isInvited() ? newest : std::nullopt;
}

std::string phraseToText (const Phrase& p)
{
    std::ostringstream out;
    out.imbue (std::locale::classic());
    for (const auto& n : p.view())
        out << (out.tellp() > 0 ? " " : "") << n.pitch << ':' << n.at / 4.0 << ':' << n.length / 4.0;
    return out.str();
}

Phrase phraseFromText (const std::string& text, std::string& error)
{
    Phrase p;
    std::istringstream words (text);
    for (std::string word; words >> word;)
    {
        std::istringstream in (word);
        in.imbue (std::locale::classic());
        double pitch = 0.0, start = 0.0, length = 0.0;
        char a = 0, b = 0;
        if (! (in >> pitch >> a >> start >> b >> length) || a != ':' || b != ':' || in.peek() != std::istringstream::traits_type::eof()
            || ! std::isfinite (pitch) || ! std::isfinite (start) || ! std::isfinite (length)
            || std::abs (pitch - std::round (pitch)) > 1.0e-9 || pitch < 0.0 || pitch > 127.0 || start < 0.0 || length <= 0.0)
        {
            error = "Cannot read the note \"" + word.substr (0, 40) + "\"; write pitch:start:length in beats";
            return {};
        }
        if (start + length > longestBeats)
        {
            error = "A phrase is at most 16 beats long";
            return {};
        }
        if (p.count == Phrase::capacity)
        {
            error = "A phrase has at most 24 notes";
            return {};
        }
        p.add ({ (int) std::lround (pitch), (int) std::lround (start * 4.0), std::max (1, (int) std::lround (length * 4.0)) });
    }
    if (p.empty())
        error = "No notes";
    return p;
}
} // namespace aurora::jam
