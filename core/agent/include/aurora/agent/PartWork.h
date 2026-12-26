// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Agent.h"
#include "aurora/theory/AudioHarmony.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

/** You say the goal, Aurora writes the part, looks and listens whether it is
    what you asked for, and if not takes it back and tries another way.

    First version: chords and drums, on new tracks only, so nothing that was
    there can be hurt. Rules and theory, no model. It checks what a program can
    check (right notes, right chords, in time, makes a sound), never whether it
    is beautiful. Plain C++; the caller supplies the ears. */
namespace aurora::agent::parts
{

struct Chord
{
    int root = 0;                                                ///< pitch class 0..11
    theory::ChordQuality quality = theory::ChordQuality::major;
    bool operator== (const Chord&) const = default;
};

enum class Groove { rock, fourOnTheFloor, slow };

struct Goal
{
    bool chordsWanted = false, drumsWanted = false;
    std::vector<Chord> chords;          ///< one round, as the user said it or as chosen here
    bool chordsChosenHere = false;      ///< the user named none
    theory::Key key;                    ///< for spelling the names
    int chordsPerBar = 1;               ///< 1 or 2
    std::string instrument = "piano";
    bool instrumentNamed = false;       ///< then another attempt keeps it
    Groove groove = Groove::rock;
    int bars = 4;
    double beatsPerBar = 4.0;           ///< in quarter notes
    int beatUnit = 4;
    std::optional<double> tempo;        ///< when the user named one
    std::string request;

    double lengthBeats() const          { return bars * beatsPerBar; }
};

struct Reading
{
    std::optional<Goal> goal;
    std::string question;               ///< it is a request for a part, but this is in the way
    bool isForMe() const                { return goal.has_value() || ! question.empty(); }
};

/** Reads "写四小节 C G Am F 的和弦加鼓". Empty when the words ask for something
    else, ask a question, or tell a story. `project` is get_project's answer. */
Reading read (const std::string& request, const Json& project);

/** The goal in the user's words, one line each, for the preview. */
std::string describe (const Goal&);

/** The steps for the goal, on new tracks after the existing ones. Another
    attempt (0, 1, 2) reaches the same goal in another way. */
Plan plan (const Goal&, const Json& project, int attempt);

/** How loud a track is between two beats, 0 = silence; negative = could not listen. */
using Listen = std::function<double (int track, double fromBeat, double toBeat)>;

struct Finding
{
    bool good = false;
    std::string text;
};

/** Looks at what is really in the project now, not at what was sent.
    `firstTrack` is the number of the first new track. */
std::vector<Finding> check (const Goal&, const Agent&, int firstTrack, const Listen&);

constexpr int maxAttempts = 3;

struct Outcome
{
    bool good = false;
    bool changed = false;               ///< something is in the project now
    int attempts = 0;
    std::string text;                   ///< for the user
};

/** Runs the approved change and keeps going until the checks pass, at most
    maxAttempts times. What did not pass is undone before the next attempt,
    and also after the last one: the project is then as it was. */
Outcome workUntilRight (Agent&, const Goal&, PendingChange&& approved, const Listen&);

} // namespace aurora::agent::parts
