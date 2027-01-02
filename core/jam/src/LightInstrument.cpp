// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/LightInstrument.h"

#include <algorithm>
#include <cmath>

namespace aurora::jam
{
PitchGuide::Result PitchGuide::update (float height, double time, Key key, VoiceKind kind) noexcept
{
    if (! std::isfinite (height) || ! std::isfinite (time))
        return { (float) note, note };
    const auto want = (float) lowestNoteOf (kind) + (float) voiceRange * std::clamp (height, 0.0f, 1.0f);
    if (started && time > last)
    {
        const auto dt = (float) std::clamp (time - last, 0.004, 0.2);
        speed += (std::abs (want - wanted) / dt - speed) * (1.0f - std::exp (-dt / 0.06f));
    }
    auto next = key.nearest (want);
    if (started && key.contains (note) && std::abs ((float) note - want) < std::abs ((float) next - want) + 0.3f)
        next = note;   // does not flutter between two notes
    started = true;
    wanted = want;
    last = time;
    note = next;
    const auto freedom = 0.92f * std::clamp ((speed - 9.0f) / 22.0f, 0.0f, 1.0f);
    return { (float) note + (want - (float) note) * freedom, note };
}

//==============================================================================
void LightInstrument::setOpen (bool shouldBeOpen) noexcept
{
    for (auto& h : hands)
        h.loud.store (0.0f, std::memory_order_relaxed);
    bandWish.store (0, std::memory_order_relaxed);
    open.store (shouldBeOpen, std::memory_order_release);
}

void LightInstrument::setKey (Key k) noexcept
{
    tonic.store (((k.tonic % 12) + 12) % 12, std::memory_order_relaxed);
    minor.store (k.minor, std::memory_order_relaxed);
    (void) setChords (chordText);   // degrees and a style's own chords move with the key
}

void LightInstrument::setStyle (Style s)
{
    song.style = s;
    (void) setChords (chordText);
}

std::string LightInstrument::setChords (const std::string& text)
{
    auto wanted = song;
    if (text.empty())
        useOwnChords (wanted, getKey());
    else if (const auto why = readChords (text, getKey(), wanted); ! why.empty())
        return why;
    chordText = text;
    if (! (wanted == song))
        song = wanted;
    sendSong();
    return {};
}

void LightInstrument::sendSong()
{
    auto s = song;
    if (following && projectSong.count > 0)
    {
        s = projectSong;
        s.style = song.style;
        s.goesRound = false;
    }
    songFeed.set (s);
}

void LightInstrument::follow (double beat, const Song& chords)
{
    if (! std::isfinite (beat))
        return;
    if (! following || ! (chords == projectSong))
    {
        following = true;
        projectSong = chords;
        sendSong();
    }
    clockFeed.set ({ true, std::max (0.0, beat), getClock() });
}

void LightInstrument::stopFollowing()
{
    if (! following)
        return;
    following = false;
    clockFeed.set ({});
    sendSong();
}

Key LightInstrument::getKey() const noexcept
{
    return { tonic.load (std::memory_order_relaxed), minor.load (std::memory_order_relaxed) };
}

void LightInstrument::sing (std::size_t hand, PitchGuide::Result p, float bright, float loud) noexcept
{
    if (hand >= numHands)
        return;
    auto& h = hands[hand];
    h.pitch.store (p.pitch, std::memory_order_relaxed);
    h.note.store (p.note, std::memory_order_relaxed);
    h.bright.store (bright, std::memory_order_relaxed);
    h.loud.store (loud, std::memory_order_relaxed);
}

LightInstrument::Shown LightInstrument::getShown() const noexcept
{
    Shown s;
    s.playing = shownPlaying.load (std::memory_order_relaxed);
    s.step = shownStep.load (std::memory_order_relaxed);
    s.speaker = shownSpeaker.load (std::memory_order_relaxed);
    s.heardNote = shownHeard.load (std::memory_order_relaxed);
    s.bpm = shownBpm.load (std::memory_order_relaxed);
    s.inputLevel = shownInput.load (std::memory_order_relaxed);
    s.guest = shownGuest.load (std::memory_order_relaxed);
    s.spokenNote = shownNote.load (std::memory_order_relaxed);
    s.loudness = shownLoudness.load (std::memory_order_relaxed);
    if (const auto c = shownChord.load (std::memory_order_relaxed); c >= 0)
        s.chord = ChordOf { c / 16, (ChordOf::Kind) (c % 16) };
    const auto e = shownExchange.load (std::memory_order_relaxed);
    s.exchange = { (int) ((e >> 8) & 0xff) - 2, (int) (e & 0xff) - 2, (std::uint32_t) (e >> 32) };
    return s;
}

void LightInstrument::prepare (double rate)
{
    sampleRate = std::isfinite (rate) && rate > 1000.0 ? rate : 48000.0;
    echo.prepare (sampleRate);
    yourSound.prepare (sampleRate);
    guitarEar.prepare (sampleRate);
}

std::optional<Key> LightInstrument::takeHeardKey() noexcept
{
    const auto k = heardKey.exchange (-1, std::memory_order_acq_rel);
    return k < 0 ? std::nullopt : std::optional<Key> (Key { k / 2, k % 2 == 1 });
}

void LightInstrument::beginBand() noexcept
{
    band.start();
    untilStep = 0.03 * sampleRate;
    beatAt = seconds + 0.03;
    owed = 0.0;
}

bool LightInstrument::isLed() const noexcept
{
    return listening && hasTempoFromYou() && ! projectClock.runs;
}

/** They have heard you alone. On your next beat they come in, where your bar is by then. */
void LightInstrument::beginWithYou() noexcept
{
    const auto count = tempoEar.getCount();
    if (count == 0 || band.isRunning() || waitForStart)
        return;
    const auto now = seconds;
    const bool enough = now - tempoEar.getFirst() > 5.0 || now - tempoEar.getLast() > 1.2;
    const auto b = struckNew || enough ? tempoEar.find (yourBpm > 0.0 ? yourBpm : askedBpm, swings (band.getSong().style), enough) : std::nullopt;
    struckNew = false;
    if (b)
    {
        yourBpm = b->bpm;
        band.setBpm (yourBpm);
        const auto beat = 60.0 / yourBpm;
        const auto firstBeat = b->at + std::round ((tempoEar.getFirst() - b->at) / beat) * beat;
        const auto n = std::max (0.0, std::ceil ((seconds + 0.01 - firstBeat) / beat));
        beginBand();
        band.goTo (4 * ((int) n % 4));
        beatAt = firstBeat + n * beat;
        untilStep = (beatAt - seconds) * sampleRate;
    }
    else if (enough)
        beginBand();                            // only a few notes: at the tempo that was asked for
}

/** A new stroke: are they still with you? */
void LightInstrument::followYou() noexcept
{
    struckNew = false;
    const auto to = tempoEar.lead ({ band.getBpm(), beatAt + owed }, swings (band.getSong().style));
    if (std::abs (to.bpm / band.getBpm() - 1.0) > 1.0e-9)
    {
        // What is left of this step gets longer or shorter, too.
        untilStep *= band.getBpm() / to.bpm;
        yourBpm = to.bpm;
        band.setBpm (to.bpm);
    }
    owed = to.at - beatAt;
}

/** Your guitar's note on the tape, like a hand's. */
void LightInstrument::endGuitarNote (double when) noexcept
{
    if (guitarHeld.note < 0)
        return;
    TapeEvent e;
    e.kind = TapeEvent::Kind::handOff;
    e.hand = guitarHand;
    e.time = when;
    e.sound.pitch = guitarHeld.note;
    e.sound.level = guitarHeld.loudest;
    e.voice = guitarHeld.voice;
    tapeFeed.push (e);
    guitarHeld = {};
}

void LightInstrument::hearInput (const float* mono, std::size_t count) noexcept
{
    const bool wanted = hasGuitarEar() && open.load (std::memory_order_acquire) && mono != nullptr;
    if (wanted != listening)
    {
        listening = wanted;
        endGuitarNote (lastGuitar);
        guitarEar.reset();
        keyEar.reset();
        keyTold.reset();
        tempoEar.reset();
        yourBpm = owed = 0.0;
        lastLoud = -100.0;
        shownHeard.store (-1, std::memory_order_relaxed);
        shownInput.store (0.0f, std::memory_order_relaxed);
    }
    if (! wanted)
        return;

    guitarEar.process (mono, count, [&] (GuitarEar::Heard h, double at) noexcept
    {
        const auto now = seconds + at;
        if (! band.isRunning() && ! waitForStart && h.picked && ! isLed())
            beginBand();
        band.hear (h.note, h.loudness, now, h.picked);
        keyEar.hear (h.note, h.picked, now - lastGuitar);
        if (h.picked)
        {
            guitarNotes.fetch_add (1, std::memory_order_relaxed);
            endGuitarNote (std::min (now, lastGuitar + 0.02));
            guitarHeld = { h.note, getVoice(), h.loudness };
            TapeEvent e;
            e.kind = TapeEvent::Kind::handOn;
            e.hand = guitarHand;
            e.time = now;
            e.sound.pitch = h.note;
            e.sound.level = h.loudness;
            e.voice = guitarHeld.voice;
            tapeFeed.push (e);
        }
        guitarHeld.loudest = std::max (guitarHeld.loudest, h.loudness);
        lastGuitar = now;
    },
    [&] (double at) noexcept
    {
        tempoEar.strike (seconds + at - roundTrip.load (std::memory_order_relaxed));
        struckNew = true;
    });
    if (const auto k = keyEar.get(); k && ! (keyTold && *keyTold == *k))
    {
        keyTold = k;
        heardKey.store (k->tonic * 2 + (k->minor ? 1 : 0), std::memory_order_release);
    }

    // What the brain may hear, too: kept until render() mixes it in. Not the cable's noise between two phrases.
    const auto end = seconds + (double) count / sampleRate;
    if (guitarEar.isLoud())
        lastLoud = end;
    inputCount = std::min (count, input.size());
    inputAt = 0;
    auto top = guitarPeak.load (std::memory_order_relaxed);
    for (std::size_t i = 0; i < inputCount; ++i)
        if (std::isfinite (mono[i]))
            top = std::max (top, std::min (1.0f, std::abs (mono[i])));
    guitarPeak.store (top, std::memory_order_relaxed);
    for (std::size_t i = 0; i < inputCount; ++i)
        input[i] = end - lastLoud < 1.0 && std::isfinite (mono[i]) ? std::clamp (mono[i], -1.0f, 1.0f) : 0.0f;
    shownInput.store (std::min (1.0f, guitarEar.getLevel() * 3.0f), std::memory_order_relaxed);
}

void LightInstrument::render (float* mono, std::size_t count) noexcept
{
    if (! open.load (std::memory_order_acquire) && gate < 1.0e-4f)
    {
        if (band.isRunning())
            band.stop();
        waitForStart = false;
        shownPlaying.store (false, std::memory_order_relaxed);
        shownSpeaker.store (nobody, std::memory_order_relaxed);
        shownLoudness.store (0.0f, std::memory_order_relaxed);
        return;
    }
    while (count > 0)
    {
        const auto n = std::min (count, blockSize);
        renderBlock (mono, n);
        mono += n;
        count -= n;
    }
}

/** A hand's note begins, ends or becomes another one. */
void LightInstrument::tellTape (std::size_t hand, float loud, int note, VoiceKind kind) noexcept
{
    auto& h = held[hand];
    const auto now = loud > 0.05f ? note : -1;
    if (h.note >= 0)
        h.loudest = std::max (h.loudest, loud);
    if (now == h.note && (now < 0 || kind == h.voice))
        return;
    TapeEvent e;
    e.hand = (int) hand;
    e.time = seconds;
    if (h.note >= 0)
    {
        e.kind = TapeEvent::Kind::handOff;
        e.sound.pitch = h.note;
        e.sound.level = h.loudest;
        e.voice = h.voice;
        tapeFeed.push (e);
    }
    h = { now, kind, std::max (0.0f, loud) };
    if (now >= 0)
    {
        e.kind = TapeEvent::Kind::handOn;
        e.sound.pitch = now;
        e.sound.level = loud;
        e.voice = kind;
        tapeFeed.push (e);
    }
}

/** The project plays along: the next step comes when its beat does. A jump at once,
    a little drift little by little, so that nobody hears it. */
void LightInstrument::keepTime() noexcept
{
    (void) clockFeed.get (projectClock);
    if (! projectClock.runs || ! band.isRunning())
        return;
    const auto now = projectClock.beat * 4.0 + (seconds - projectClock.at) / band.sixteenth();
    const auto wanted = (band.startOf (band.getStep()) - now) * band.sixteenth() * sampleRate;
    const auto off = wanted - untilStep;
    if (std::abs (off) > 0.06 * sampleRate)
    {
        auto step = std::max (0, (int) now - 3);
        while (band.startOf (step) < now)
            ++step;
        band.goTo (step);
        untilStep = (band.startOf (step) - now) * band.sixteenth() * sampleRate;
    }
    else
        untilStep = std::max (0.0, untilStep + 0.08 * off);
}

void LightInstrument::renderBlock (float* mono, std::size_t count) noexcept
{
    const auto rate = (float) sampleRate;
    const bool wanted = open.load (std::memory_order_acquire);
    mine.fill (0.0f);
    theirs.fill (0.0f);

    band.setKey (getKey());
    if (const auto asked = bpm.load (std::memory_order_relaxed); ! (asked == askedBpm))
    {
        askedBpm = asked;                       // somebody set it by hand: that counts, until you lead away from it
        yourBpm = owed = 0.0;
        tempoEar.reset();
    }
    band.setBpm (isLed() && yourBpm > 0.0 ? yourBpm : askedBpm);
    if (songFeed.get (newSong))
        band.setSong (newSong);
    band.setMood (mood.load (std::memory_order_relaxed));
    band.setManner (getManner());
    band.setGuitar (hasGuitarEar());
    for (std::size_t i = 0; i < numPlayers; ++i)
        band.setPresent ((Player) i, players[i].load (std::memory_order_relaxed));

    if (const auto wish = bandWish.exchange (0, std::memory_order_acq_rel); wish > 0)
    {
        waitForStart = false;
        if (wish == 1 && ! band.isRunning())
            beginBand();
    }
    else if (wish < 0)
    {
        waitForStart = true;
        if (band.isRunning())
        {
            TapeEvent e;
            e.kind = TapeEvent::Kind::silence;
            e.time = seconds;
            tapeFeed.push (e);
        }
        band.stop();
        sounds.silence();
    }

    // The hands. The one that is further to the front of the line is the one they listen to.
    int note = -1;
    float loudest = 0.0f;
    const auto kind = getVoice();
    for (std::size_t i = 0; i < numHands; ++i)
    {
        const auto loud = wanted ? hands[i].loud.load (std::memory_order_relaxed) : 0.0f;
        tellTape (i, loud, hands[i].note.load (std::memory_order_relaxed), kind);
        voices[i].setKind (kind);
        voices[i].sing (hands[i].pitch.load (std::memory_order_relaxed), hands[i].bright.load (std::memory_order_relaxed), loud);
        voices[i].render (mine.data(), count, rate);
        if (loud > 0.05f && loud > loudest * 1.2f)
        {
            loudest = loud;
            note = hands[i].note.load (std::memory_order_relaxed);
        }
    }
    if (note >= 0)
    {
        if (! band.isRunning() && ! waitForStart)
            beginBand();
        band.hear (note, loudest, seconds);
    }

    if (const auto answer = guest.takeAnswer())
        band.hearGuest (*answer);

    keepTime();
    if (! isLed())
        owed = 0.0;
    else if (! band.isRunning())
        beginWithYou();
    else if (struckNew)
        followYou();

    // The players: every step on its very sample.
    std::size_t done = 0;
    while (done < count)
    {
        auto until = count - done;
        if (band.isRunning())
        {
            if (untilStep < 1.0)
            {
                const auto now = seconds + (double) done / sampleRate;
                const auto at = band.getStep();
                const auto length = band.stepSeconds(), intoBar = (band.startOf (at) - band.startOf (at - at % 16)) * band.sixteenth();
                const auto list = band.step (now);
                if (const auto& yours = band.getYours(); yours.count != yoursTold)
                {
                    yoursTold = yours.count;
                    guest.tellYours ({ yours.phrase, yours.count, yours.endStep, band.getBpm(), getKey(), band.getDegree(), band.getChord(), band.getSong().style });
                }
                auto* const out = tap.load (std::memory_order_acquire);
                for (const auto& s : list.view())
                {
                    tapeFeed.push ({ TapeEvent::Kind::sound, s, 0, VoiceKind::human, now, at, band.getBpm(), intoBar });
                    const bool sent = out != nullptr && out->sends (playerOf (s.kind));
                    if (sent)
                        out->push (s, now);
                    if (! (sent && out->replaces()))
                        sounds.play (s, rate);
                }
                // What they are behind or ahead goes into the steps bit by bit: nobody hears them hurry.
                const auto moved = std::clamp (owed, -0.12 * length, 0.12 * length);
                owed -= moved;
                if (at % 4 == 0)
                    beatAt = now;
                beatAt += moved;
                untilStep += (length + moved) * sampleRate;
            }
            until = std::min (until, (std::size_t) std::max (1.0, untilStep));
            untilStep -= (double) until;
        }
        sounds.render (theirs.data() + done, until, rate);
        done += until;
    }
    seconds += (double) count / sampleRate;
    shownClock.store (seconds, std::memory_order_release);

    // Before the echo; your guitar goes here, never to the speakers.
    yours.fill (0.0f);
    for (std::size_t i = 0; i < count; ++i)
        yours[i] = mine[i] + (inputAt < inputCount ? input[inputAt++] : 0.0f);
    yourSound.push (yours.data(), yours.data(), count);
    if (guitarHeld.note >= 0 && seconds - lastGuitar > 0.08)
        endGuitarNote (lastGuitar);
    if (listening)
        shownHeard.store (guitarHeld.note, std::memory_order_relaxed);
    echo.render (mine.data(), theirs.data(), count);
    const auto step = 1.0f / (0.03f * rate);
    float square = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
    {
        gate = std::clamp (gate + (wanted ? step : -step), 0.0f, 1.0f);
        const auto v = gate * std::tanh (0.9f * (mine[i] + 0.8f * theirs[i]));   // never louder than full
        square += v * v;
        mono[i] += v;
        yours[i] = v;
    }
    if (listening)
        guitarEar.hearOwn (yours.data(), count);

    loudness += (std::sqrt (square / (float) count) - loudness) * 0.15f;
    shownLoudness.store (std::min (1.0f, loudness * 3.0f), std::memory_order_relaxed);
    shownPlaying.store (band.isRunning(), std::memory_order_relaxed);
    shownBpm.store (band.getBpm(), std::memory_order_relaxed);
    const auto under = band.getChord();
    shownChord.store (under ? under->root * 16 + (int) under->kind : -1, std::memory_order_relaxed);
    shownStep.store (band.getStep(), std::memory_order_relaxed);
    shownSpeaker.store (band.getSpeaker(), std::memory_order_relaxed);
    shownGuest.store (band.isGuestSpeaking(), std::memory_order_relaxed);
    shownNote.store (band.getSpokenNote(), std::memory_order_relaxed);
    const auto e = band.getLastExchange();
    shownExchange.store (((std::uint64_t) e.count << 32) | ((std::uint64_t) (e.from + 2) << 8) | (std::uint64_t) (e.to + 2), std::memory_order_relaxed);
}
} // namespace aurora::jam
