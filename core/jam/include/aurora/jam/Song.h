// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Harmony.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/** What all the players share: the style, and the chord of every bar. */
namespace aurora::jam
{
/** How the accompaniment plays. own: as the players feel, by what you play. */
enum class Style : int { own, blues, jazz, rock, funk, bossa, lofi, house, ballad };
inline constexpr int numStyles = 9;

const char* styleId (Style) noexcept;                       ///< "blues"
const char* styleName (Style) noexcept;                     ///< "蓝调", for the screen
std::optional<Style> parseStyle (std::string_view id) noexcept;
/** The style the words name, in simplified or traditional Chinese or English. */
std::optional<Style> styleIn (const std::string& words);
/** Eighth notes in threes: long, short. */
bool swings (Style) noexcept;

struct ChordOf
{
    enum class Kind : int { major, minor, dominant7, major7, minor7, diminished };
    int root = 0;                                           ///< 0 = C ... 11 = B
    Kind kind = Kind::major;

    bool operator== (const ChordOf&) const = default;
    /** Three or four notes in a middle position, and how many. */
    struct Notes { std::array<int, 4> pitch {}; std::size_t count = 0; };
    Notes notes() const noexcept;
    bool contains (int note) const noexcept;
    int bass() const noexcept;                              ///< MIDI 31..43
};
std::string chordName (ChordOf);                            ///< "Bb7"

/** Fixed size: it goes to the audio thread. */
struct Song
{
    static constexpr std::size_t maxBars = 64;
    Style style = Style::own;
    std::array<std::optional<ChordOf>, maxBars> bars {};    ///< none: the players choose by what you play
    std::size_t count = 0;                                  ///< 0: they choose all of them
    int firstBar = 0;                                       ///< the bar that bars[0] stands for
    bool goesRound = true;                                  ///< after the last bar comes the first

    bool operator== (const Song&) const = default;
    std::optional<ChordOf> at (int bar) const noexcept;
};

/** "C7 F7 | G7", or degrees of the key as in "1 4 5". One chord a bar. @return why not, or empty */
std::string readChords (std::string_view text, Key, Song& into);
/** What a style plays when nobody names chords; the blues has its twelve bars. */
void useOwnChords (Song&, Key) noexcept;
/** "C7 F7 C7 C7 ..." */
std::string chordsInWords (const Song&);

/** The newest value from one thread for one other; no locks, no allocation. */
template <typename T>
class Latest
{
public:
    void set (const T& v) noexcept
    {
        slots[(std::size_t) mine] = v;
        mine = middle.exchange (mine | fresh, std::memory_order_acq_rel) & 3;
    }
    /** @return whether there was something new */
    bool get (T& v) noexcept
    {
        if ((middle.load (std::memory_order_relaxed) & fresh) == 0)
            return false;
        theirs = middle.exchange (theirs, std::memory_order_acq_rel) & 3;
        v = slots[(std::size_t) theirs];
        return true;
    }
private:
    static constexpr int fresh = 4;
    std::array<T, 3> slots {};
    int mine = 0, theirs = 2;
    std::atomic<int> middle { 1 };
};
} // namespace aurora::jam
