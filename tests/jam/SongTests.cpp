// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/Conductor.h"
#include "aurora/jam/LightInstrument.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <vector>

using namespace aurora::jam;

namespace
{
constexpr int rate = 48000;

/** What sounded, with the time of each. */
struct Heard
{
    std::unique_ptr<LightInstrument> studio = std::make_unique<LightInstrument>();
    std::vector<TapeEvent> events;
    std::vector<float> block = std::vector<float> (480);

    Heard()
    {
        studio->prepare (rate);
        studio->setOpen (true);
    }
    /** @param each called before every block of 10 ms */
    template <typename F> void run (double seconds, F each)
    {
        for (int i = (int) std::lround (seconds * 100.0); --i >= 0;)
        {
            each();
            studio->render (block.data(), block.size());
            while (const auto e = studio->getTapeFeed().pop())
                events.push_back (*e);
        }
    }
    void run (double seconds) { run (seconds, [] {}); }
};

bool isDrum (const TapeEvent& e) { return e.sound.kind == Sound::Kind::kick || e.sound.kind == Sound::Kind::snare || e.sound.kind == Sound::Kind::hat; }
}

TEST_CASE ("Song: chords by name and by degree, and nonsense is refused", "[jam][song]")
{
    Song s;
    REQUIRE (readChords ("C7 F7 | G7, Bbmaj7 F#m7 Bdim", {}, s).empty());
    CHECK (chordsInWords (s) == "C7 F7 G7 Bbmaj7 Gbm7 Bdim");
    CHECK (s.at (0)->notes().count == 4);
    CHECK (s.at (6) == s.at (0));
    CHECK (s.at (-1) == s.at (5));
    CHECK (s.at (0)->bass() == 36);
    for (int root = 0; root < 12; ++root)
    {
        const ChordOf c { root, ChordOf::Kind::dominant7 };
        CHECK ((c.bass() >= 31 && c.bass() <= 43 && c.bass() % 12 == root));
        for (std::size_t i = 0; i < 4; ++i) CHECK ((c.contains (c.notes().pitch[i]) && c.notes().pitch[i] >= 50 && c.notes().pitch[i] <= 61));
    }
    REQUIRE (readChords ("1-5-6-4", { 7, false }, s).empty());
    CHECK (chordsInWords (s) == "G D Em C");
    REQUIRE (readChords ("1564", {}, s).empty());
    CHECK (s.count == 4);
    s.style = Style::blues;
    REQUIRE (readChords ("1 4 5", { 9, false }, s).empty());
    CHECK (chordsInWords (s) == "A7 D7 E7");
    const auto before = s;
    for (const char* bad : { "", " | ", "H7", "C11x", "8", "Cmaj77", "1 2 9", "C C C C C C C C C C C C C C C C C C C C C C C C C C C C C C C C C" })
    {
        INFO (bad);
        CHECK (! readChords (bad, {}, s).empty());
        CHECK (s == before);
    }
}

TEST_CASE ("Song: a style is heard out of the user's words", "[jam][song]")
{
    CHECK (styleIn ("换成蓝调风格") == Style::blues);
    CHECK (styleIn ("來點藍調") == Style::blues);
    CHECK (styleIn ("Bossa Nova please") == Style::bossa);
    CHECK (styleIn ("rock!") == Style::rock);
    CHECK (styleIn ("rocket") == std::nullopt);
    CHECK (styleIn ("warehouse") == std::nullopt);
    CHECK (styleIn ("大声一点") == std::nullopt);
    for (int i = 0; i < numStyles; ++i)
        CHECK (parseStyle (styleId ((Style) i)) == (Style) i);
    CHECK (parseStyle ("polka") == std::nullopt);
}

TEST_CASE ("Song: every style has its own beat, stays on the chords, and nobody plays who rests", "[jam][song]")
{
    std::set<std::vector<int>> beats;
    for (int i = 1; i < numStyles; ++i)
    {
        const auto style = (Style) i;
        INFO (styleId (style));
        Players band;
        Song song;
        song.style = style;
        useOwnChords (song, {});
        REQUIRE (song.count > 0);
        band.setSong (song);
        band.start();
        std::vector<int> beat;
        for (int step = 0; step < 16 * 12; ++step)
        {
            const auto chord = song.at (step / 16);
            const auto list = band.step (step * 0.1);
            for (const auto& s : list.view())
            {
                CHECK ((s.level > 0.0f && s.level < 1.0f && s.seconds > 0.0f));
                if (s.kind == Sound::Kind::piano || s.kind == Sound::Kind::pad) CHECK (chord->contains (s.pitch));
                if (s.kind == Sound::Kind::bass && step % 16 == 0)              CHECK (s.pitch % 12 == chord->root);
                if (step < 32 && (s.kind == Sound::Kind::kick || s.kind == Sound::Kind::snare || s.kind == Sound::Kind::hat))
                    beat.push_back ((int) std::lround (band.startOf (step) * 40.0) + (int) s.kind);
            }
        }
        CHECK (beats.insert (beat).second);
        for (int p = 0; p < (int) numPlayers; ++p)
            band.setPresent ((Player) p, false);
        for (int step = 0; step < 64; ++step)
            CHECK (band.step (30.0 + step * 0.1).view().empty());
    }
}

TEST_CASE ("Song: the blues has twelve bars, in the key, and swings", "[jam][song]")
{
    Heard h;
    h.studio->setKey ({ 7, false });
    h.studio->setStyle (Style::blues);
    CHECK (chordsInWords (h.studio->getSong()) == "G7 C7 G7 G7 C7 C7 G7 G7 D7 C7 G7 D7");
    h.studio->setKey ({ 0, false });
    CHECK (h.studio->getSong().at (0) == ChordOf { 0, ChordOf::Kind::dominant7 });
    h.studio->setBpm (120.0);
    h.studio->startBand();
    h.run (4.5);
    // Beats every half second; the off-beat comes after two thirds of one.
    std::vector<double> hats;
    for (const auto& e : h.events)
        if (e.sound.kind == Sound::Kind::hat) hats.push_back (e.time);
    REQUIRE (hats.size() > 8);
    for (std::size_t i = 0; i + 2 < 8; i += 2)
    {
        CHECK (hats[i + 1] - hats[i] == Catch::Approx (1.0 / 3.0).margin (0.001));
        CHECK (hats[i + 2] - hats[i] == Catch::Approx (0.5).margin (0.001));
    }
    CHECK (h.studio->getShown().chord.has_value());

    // Chords the user names stay when the style changes; none named: the new style's own.
    REQUIRE (h.studio->setChords ("Am F C G").empty());
    h.studio->setStyle (Style::rock);
    CHECK (chordsInWords (h.studio->getSong()) == "Am F C G");
    CHECK (! h.studio->setChords ("Am Q").empty());
    CHECK (chordsInWords (h.studio->getSong()) == "Am F C G");
    REQUIRE (h.studio->setChords ("").empty());
    CHECK (chordsInWords (h.studio->getSong()) == "C F G F");
}

TEST_CASE ("Song: a guest's note that would rub against the chord takes the chord's", "[jam][song][guest]")
{
    Players band;
    Song song;
    song.style = Style::blues;
    REQUIRE (readChords ("C7", {}, song).empty());
    band.setSong (song);
    band.start();
    (void) band.step (0.0);
    Phrase p;
    p.guest = 1;
    for (int i = 0; i < 4; ++i) p.add ({ std::array { 71, 72, 74, 71 }[(std::size_t) i], i * 2, 2 });
    band.hearGuest (p);
    std::vector<int> played;
    for (int step = 1; step < 20; ++step)
        for (const auto& s : band.step (step * 0.1).view())
            if (s.guest == 1) played.push_back (s.pitch);
    CHECK (played == std::vector<int> { 70, 72, 74, 70 });
}

TEST_CASE ("Song: with a project the players keep its bars, tempo and chords, also after a jump", "[jam][song]")
{
    const auto style = GENERATE (Style::own, Style::rock, Style::blues);
    INFO (styleId (style));
    Heard h;
    h.studio->setStyle (style);
    h.studio->setBpm (100.0);
    Song project;
    REQUIRE (readChords ("C7 C7 F7 G7 Am Dm Bb Eb", {}, project).empty());
    double beat = 5.3;                       // in the middle of the second bar
    const auto perBlock = 0.01 * 100.0 / 60.0;
    std::vector<std::pair<double, double>> beatAt;     // clock, beat
    h.studio->startBand();
    const auto play = [&]
    {
        // The playhead is only known roughly, as from another thread.
        h.studio->follow (beat + ((int) (beat * 1000.0) % 3 - 1) * 0.004, project);
        beatAt.push_back ({ h.studio->getClock(), beat });
        beat += perBlock;
    };
    const auto check = [&] (double after)
    {
        int seen = 0;
        for (const auto& e : h.events)
        {
            if (e.time < after || e.kind != TapeEvent::Kind::sound || ! isDrum (e)) continue;
            const auto [clock, b] = *std::prev (std::upper_bound (beatAt.begin(), beatAt.end(), std::pair { e.time + 1.0e-9, 1.0e9 }));
            const auto real = b + (e.time - clock) * 100.0 / 60.0;
            Players feel; Song s; s.style = style; feel.setSong (s);
            CHECK (std::abs (real - feel.startOf (e.step) / 4.0) < 0.03);    // 18 ms
            ++seen;
        }
        CHECK (seen > 10);
        for (const auto& e : h.events)
            if (e.time > after && e.sound.kind == Sound::Kind::bass && e.step % 16 == 0 && e.step / 16 < 8)
                CHECK (e.sound.pitch % 12 == project.at (e.step / 16)->root);
    };
    h.run (6.0, play);
    check (0.5);
    h.events.clear(); beatAt.clear();
    beat = 24.0;                                        // the user clicks somewhere else
    h.run (4.0, play);
    check (h.studio->getClock() - 3.5);
    // The project stops: they go on by themselves, with their own chords again.
    h.studio->stopFollowing();
    h.events.clear();
    h.run (3.0);
    CHECK (h.events.size() > 10);
}

TEST_CASE ("Conductor: plain orders are understood; questions and stories order nothing", "[jam][song]")
{
    const auto guests = [] (const char* w) { return orderIn (w).guests; };
    for (const char* w : { "请乐手进来", "叫史丹佛進來", "請 Magenta 一起彈", "请大家进来", "invite Stanford" }) { INFO (w); CHECK (guests (w) == true); CHECK (orderIn (w).isWhole); }
    for (const char* w : { "叫史丹佛停", "请乐手离开", "大家停", "不要叫乐手进来", "Stanford, stop" }) { INFO (w); CHECK (guests (w) == false); }
    CHECK (orderIn ("大家停").band == false);
    CHECK (orderIn ("开始伴奏").band == true);
    CHECK (orderIn ("伴奏关掉").band == false);
    CHECK (orderIn ("换蓝调").style == Style::blues);
    CHECK (orderIn ("換成爵士風格").isWhole);
    const auto both = orderIn ("来个蓝调伴奏，请史丹佛进来");
    CHECK ((both.band == true && both.style == Style::blues && both.guests == true));
    for (const char* w : { "史丹佛怎么没进来？", "你会弹蓝调吗", "刚才叫史丹佛进来了", "今天好累", "把第二轨停掉", "不要蓝调", "" }) { INFO (w); CHECK (orderIn (w).empty()); }
    // The brain has to write this; the players do not take it for themselves.
    CHECK (orderIn ("第五拍开始写四小节蓝调钢琴").empty());
    CHECK (! orderIn ("换蓝调，速度快一点").isWhole);
}
