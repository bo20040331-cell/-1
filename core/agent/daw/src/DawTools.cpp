// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/DawTools.h"

#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/MixerCommands.h"
#include "aurora/engine/MidiCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/project/ProjectCommands.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <sstream>
#include <map>
#include <set>
#include <filesystem>
#include <cstdlib>
#include <optional>
#include <utility>

namespace aurora::agent
{

using core::Result;

namespace
{
    /** Readable numbers for AI clients: the engine stores gains as floats, so 0 dB can read back as -2.4e-7. */
    double roundToHundredths (double value)
    {
        const auto r = std::round (value * 100.0) / 100.0;
        return r == 0.0 ? 0.0 : r;   // no "-0"
    }

    /** Beats as people read them: 224, not 223.99999999999997. */
    double roundBeats (double value)
    {
        const auto r = std::round (value * 10000.0) / 10000.0;
        return r == 0.0 ? 0.0 : r;
    }

    std::string lowerAscii (std::string s)
    {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char> (c - 'A' + 'a');
        return s;
    }

    ToolParameter trackNumberParameter()
    {
        return { "track", ParameterType::integer, "Track number, 1 = the top track", false, 1.0, std::nullopt, {} };
    }

    ToolParameter trackNameParameter()
    {
        return { "track_name", ParameterType::string, "Track name (case-insensitive), instead of the number", false, std::nullopt, std::nullopt, {} };
    }

    const std::vector<std::vector<std::string>> trackOneOf { { "track" }, { "track_name" } };

    /** "value" or the current value plus "change", as the arguments say. Relative
        changes are clamped to [lo, hi] ("louder" at the top stays at the top). */
    double absoluteOrChange (const Json& args, const char* absoluteKey, const char* changeKey, double current, double lo, double hi)
    {
        if (args.contains (absoluteKey) && ! args.at (absoluteKey).is_null())
            return args.at (absoluteKey).get<double>();

        return std::clamp (current + args.at (changeKey).get<double>(), lo, hi);
    }

    /** "60:0:1 64:1:0.5:90" - pitch:start:length[:velocity], beats counted from the clip's start. */
    Result parseNotes (const std::string& text, std::vector<engine::MidiNoteInfo>& notes)
    {
        constexpr std::size_t maxNotes = 2000;
        std::istringstream words (text);
        std::string word;
        while (words >> word)
        {
            if (notes.size() == maxNotes)
                return Result::fail ("At most " + std::to_string (maxNotes) + " notes in one call");
            std::array<double, 4> v { 0.0, 0.0, 0.0, 100.0 };
            std::istringstream fields (word);
            fields.imbue (std::locale::classic());
            std::size_t n = 0;
            bool good = true;
            for (; n < v.size() && good; ++n)
            {
                good = static_cast<bool> (fields >> v[n]) && std::isfinite (v[n]);
                if (good && fields.peek() == std::char_traits<char>::eof()) { ++n; break; }
                good = good && fields.get() == ':';
            }
            if (! good || n < 3 || fields.peek() != std::char_traits<char>::eof())
                return Result::fail ("Cannot read the note \"" + word + "\"; write pitch:start:length or pitch:start:length:velocity");
            if (v[0] < 0.0 || v[0] > 127.0 || v[0] != std::floor (v[0]) || v[1] < 0.0 || v[2] < 0.001 || v[3] < 1.0 || v[3] > 127.0)
                return Result::fail ("The note \"" + word + "\" is out of range (pitch 0-127, start from 0, length above 0, velocity 1-127)");
            notes.push_back ({ static_cast<int> (v[0]), v[1], v[2], static_cast<int> (v[3]) });
        }
        return notes.empty() ? Result::fail ("No notes given") : Result::ok();
    }

    /** One pattern, played again and again until the clip is full. Notes that ring past the pattern or the clip are cut there. */
    Result repeatNotes (std::vector<engine::MidiNoteInfo>& notes, double pattern, double length)
    {
        constexpr std::size_t maxNotes = 20000;
        constexpr double tiny = 1.0e-6;
        const auto once = std::move (notes);
        notes.clear();
        for (const auto& n : once)
            if (n.startBeat >= pattern - tiny)
                return Result::fail ("A note starts after the pattern of " + std::to_string (pattern) + " beats (repeat_beats)");
        if (static_cast<double> (once.size()) * std::ceil (length / pattern) > static_cast<double> (maxNotes))
            return Result::fail ("At most " + std::to_string (maxNotes) + " notes after repeating");
        for (int round = 0; round * pattern < length - tiny; ++round)
            for (auto n : once)
            {
                n.lengthBeats = std::min (n.lengthBeats, pattern - n.startBeat);
                n.startBeat += round * pattern;
                n.lengthBeats = std::min (n.lengthBeats, length - n.startBeat);
                if (n.lengthBeats >= 0.001) notes.push_back (n);
            }
        return Result::ok();
    }

    /** Empties a stretch of time on one track or on all of them, as one step. Clips are cut at its edges, so what is outside stays as it was. */
    class SilenceRangeCommand final : public commands::Command
    {
    public:
        SilenceRangeCommand (engine::EditSession& s, std::optional<engine::TrackId> onlyTrack, double fromSeconds, double toSeconds)
            : session (s), from (fromSeconds), to (toSeconds)
        {
            const auto take = [&] (const auto& clips)
            {
                for (const auto& c : clips)
                    if ((! onlyTrack || c.trackId == *onlyTrack) && c.startSeconds < to - edge && c.startSeconds + c.lengthSeconds > from + edge)
                        places.push_back ({ c.clipId, c.startSeconds, c.startSeconds + c.lengthSeconds });
            };
            take (s.getMidiClips());
            take (s.getAudioClips());
        }

        std::string getName() const override         { return "silence_range"; }
        std::string getDescription() const override  { return "Silence a Range"; }
        Result validate() const override
        {
            if (session.isRecording())  return Result::fail ("Stop recording first");
            if (places.empty())         return Result::fail ("Nothing plays there, so it is silent already");
            for (const auto& p : places)
                if (session.snapshotClip (p.id).isEmpty())
                    return Result::fail ("The clip no longer exists");
            return Result::ok();
        }
        Result apply() override
        {
            const bool again = ! before.empty();
            if (! again)
                for (const auto& p : places) before.push_back (session.snapshotClip (p.id));

            const auto r = again ? putBack() : cut();
            if (r.failed())
            {
                revert();
                if (! again) { before.clear(); kept.clear(); }
            }
            return r;
        }
        void revert() override
        {
            for (const auto& k : kept)      session.removeClip (k.id);
            for (const auto& b : before)    (void) session.restoreClip (b);
        }

    private:
        struct Place { engine::ClipId id = 0; double start = 0.0, end = 0.0; };
        struct Kept { engine::ClipId id = 0; engine::EditItemSnapshot after; };
        static constexpr double edge = engine::EditSession::minClipSeconds;

        Result cut()
        {
            for (const auto& p : places)
            {
                auto middle = p.id;
                if (p.start < from - edge)
                {
                    engine::ClipId right = 0;
                    if (auto r = session.splitClip (middle, from, right); r.failed()) return r;
                    kept.push_back ({ middle, session.snapshotClip (middle) });
                    middle = right;
                }
                if (p.end > to + edge)
                {
                    engine::ClipId right = 0;
                    if (auto r = session.splitClip (middle, to, right); r.failed())
                    {
                        if (middle != p.id) session.removeClip (middle);
                        return r;
                    }
                    kept.push_back ({ right, session.snapshotClip (right) });
                }
                if (! session.removeClip (middle)) return Result::fail ("Could not empty the clip");
            }
            return Result::ok();
        }

        /** Redo: the same clips, with the same IDs, as the first time. */
        Result putBack()
        {
            for (const auto& p : places)    session.removeClip (p.id);
            for (const auto& k : kept)
                if (auto r = session.restoreClip (k.after); r.failed()) return r;
            return Result::ok();
        }

        engine::EditSession& session;
        double from, to;
        std::vector<Place> places;
        std::vector<engine::EditItemSnapshot> before;
        std::vector<Kept> kept;
    };

    /** A MIDI clip together with its notes: one step, so a whole part is one tool call. */
    class WriteMidiClipCommand final : public commands::Command
    {
    public:
        WriteMidiClipCommand (engine::EditSession& s, engine::TrackId track, double start, double lengthInBeats, std::string name,
                              std::vector<engine::MidiNoteInfo> n)
            : session (s), clip (s, track, start, lengthInBeats, std::move (name)), length (lengthInBeats), notes (std::move (n)) {}

        std::string getName() const override         { return "write_midi_clip"; }
        std::string getDescription() const override  { return "Write MIDI Clip (" + std::to_string (notes.size()) + " notes)"; }
        Result validate() const override
        {
            for (const auto& n : notes)
                if (n.startBeat + n.lengthBeats > length + 1.0e-6)
                    return Result::fail ("A note ends after the clip's length of " + std::to_string (length) + " beats");
            return clip.validate();
        }
        Result apply() override
        {
            if (auto r = clip.apply(); r.failed())
                return r;
            engine::AddNotesCommand add (session, clip.getClipId(), notes);
            auto r = add.validate();
            if (r.wasOk())
                r = add.apply();
            if (r.failed())
                clip.revert();
            return r;
        }
        void revert() override                       { clip.revert(); }

    private:
        engine::EditSession& session;
        engine::CreateMidiClipCommand clip;
        double length;
        std::vector<engine::MidiNoteInfo> notes;
    };

    /** Where an audio or MIDI clip is. */
    struct ClipPlace { engine::TrackId track = 0; double startSeconds = 0.0; };

    Result findClip (const engine::EditSession& session, const Json& args, engine::ClipId& id, ClipPlace& place)
    {
        id = static_cast<engine::ClipId> (args.at ("clip_id").get<std::uint64_t>());
        if (const auto c = session.findMidiClip (id))        place = { c->trackId, c->startSeconds };
        else if (const auto a = session.findAudioClip (id))  place = { a->trackId, a->startSeconds };
        else return Result::fail ("There is no clip with that ID");
        return Result::ok();
    }

    Result validateExportWavPath (const Json& args)
    {
        namespace fs = std::filesystem;
        const fs::path target = fs::u8path (args.at ("path").get<std::string>());
        const fs::path rootArg = fs::u8path (args.at ("directory").get<std::string>());
        if (target.empty() || rootArg.empty() || target.is_relative() || rootArg.is_relative()) return Result::fail ("WAV path and directory must be absolute");
        std::error_code ec;
        const auto root = fs::canonical (rootArg, ec);
        if (ec || ! fs::is_directory (root)) return Result::fail ("Output directory does not exist");
        const auto parent = fs::canonical (target.parent_path(), ec);
        if (ec || parent != root) return Result::fail ("WAV file must be directly inside the specified directory");
        if (target.filename().empty() || target.filename() == "." || target.filename() == "..") return Result::fail ("WAV file name is invalid");
        if (lowerAscii (target.extension().string()) != ".wav") return Result::fail ("WAV export path must end in .wav");
        if (fs::exists (target, ec) || ec) return Result::fail ("Refusing to overwrite an existing file");
        for (const auto* variable : { "SystemRoot", "ProgramFiles", "ProgramFiles(x86)" })
        {
            if (const auto* value = std::getenv (variable); value != nullptr)
            {
                const auto forbidden = fs::weakly_canonical (fs::u8path (value), ec);
                if (! ec && isInsideDirectory (parent, forbidden))
                    return Result::fail ("Refusing to write to a Windows system or program directory");
                ec.clear();
            }
        }
        return Result::ok();
    }

    Result checkExportWav (const engine::EditSession& session, project::ProjectDocument& document, const Json& args)
    {
        if (session.isRecording()) return Result::fail ("Cannot export WAV while recording");
        if (document.getCommandBus().isInTransaction()) return Result::fail ("Cannot export WAV while a transaction is in progress");
        return validateExportWavPath (args);
    }
}

bool isInsideDirectory (const std::filesystem::path& candidate, const std::filesystem::path& directory)
{
    if (candidate.root_name() != directory.root_name()) return false;
    const auto relative = candidate.lexically_relative (directory);
    return ! relative.empty() && *relative.begin() != "..";
}

bool mayRunUnasked (const Plan& plan, const ToolRegistry& tools)
{
    static const std::set<std::string> harmlessActions { "undo", "redo", "transport", "light_instrument", "write_down_feedback" };
    return ! plan.steps.empty() && std::all_of (plan.steps.begin(), plan.steps.end(), [&tools] (const PlanStep& step)
    {
        const auto* tool = tools.find (step.tool);
        return tool != nullptr && (tool->spec.modifiesProject || harmlessActions.count (step.tool) > 0);
    });
}

Result resolveTrack (const engine::EditSession& session, const Json& args, engine::TrackId& out)
{
    const auto tracks = session.getAudioTracks();

    if (args.contains ("track") && ! args.at ("track").is_null())
    {
        const auto n = args.at ("track").get<double>();

        if (tracks.empty())
            return Result::fail ("The project has no tracks");
        if (n < 1.0 || n > static_cast<double> (tracks.size()))
            return Result::fail ("There is no track " + std::to_string (static_cast<long long> (n))
                                 + " (the project has " + std::to_string (tracks.size()) + ")");

        out = tracks[static_cast<std::size_t> (n) - 1].trackId;
        return Result::ok();
    }

    if (args.contains ("track_name") && args.at ("track_name").is_string())
    {
        const auto wanted = lowerAscii (args.at ("track_name").get<std::string>());
        engine::TrackId found = 0;
        int matches = 0;

        for (const auto& t : tracks)
            if (lowerAscii (t.name) == wanted)
            {
                found = t.trackId;
                ++matches;
            }

        if (matches == 0)
            return Result::fail ("There is no track called \"" + args.at ("track_name").get<std::string>() + "\"");
        if (matches > 1)
            return Result::fail ("Several tracks are called \"" + args.at ("track_name").get<std::string>() + "\"; use the track number");

        out = found;
        return Result::ok();
    }

    return Result::fail ("No track given");
}

Result registerDawTools (ToolRegistry& registry, engine::EditSession& session, project::ProjectDocument& document, ProjectActions projectActions)
{
    std::vector<Tool> tools;

    const auto addAction = [&] (std::string name, std::string description, std::vector<ToolParameter> parameters,
                                std::function<Result (const Json&, std::string&)> callback,
                                std::function<Result (const Json&)> check = {})
    {
        Tool t;
        t.spec.name = std::move (name); t.spec.description = std::move (description);
        t.spec.parameters = std::move (parameters); t.spec.requiresApproval = true; t.spec.modifiesProject = false;
        t.act = std::move (callback); t.checkAction = std::move (check); tools.push_back (std::move (t));
    };

    addAction ("undo", "Undo the latest project change.", {}, [&document, &session] (const Json&, std::string& result)
    {
        auto& bus = document.getCommandBus();
        if (session.isRecording()) return Result::fail ("Cannot undo while recording");
        if (bus.isInTransaction()) return Result::fail ("Cannot undo while a transaction is in progress");
        if (! bus.canUndo()) return Result::fail ("There is no change to undo");
        const auto name = bus.getUndoDescription();
        if (auto r = bus.undo(); r.failed()) return r;
        result = "Undid " + name; return Result::ok();
    }, [&document, &session] (const Json&)
    {
        const auto& bus = document.getCommandBus();
        if (session.isRecording()) return Result::fail ("Cannot undo while recording");
        if (bus.isInTransaction()) return Result::fail ("Cannot undo while a transaction is in progress");
        if (! bus.canUndo()) return Result::fail ("There is no change to undo");
        return Result::ok();
    });
    addAction ("redo", "Redo the latest undone project change.", {}, [&document, &session] (const Json&, std::string& result)
    {
        auto& bus = document.getCommandBus();
        if (session.isRecording()) return Result::fail ("Cannot redo while recording");
        if (bus.isInTransaction()) return Result::fail ("Cannot redo while a transaction is in progress");
        if (! bus.canRedo()) return Result::fail ("There is no change to redo");
        const auto name = bus.getRedoDescription();
        if (auto r = bus.redo(); r.failed()) return r;
        result = "Redid " + name; return Result::ok();
    }, [&document, &session] (const Json&)
    {
        const auto& bus = document.getCommandBus();
        if (session.isRecording()) return Result::fail ("Cannot redo while recording");
        if (bus.isInTransaction()) return Result::fail ("Cannot redo while a transaction is in progress");
        if (! bus.canRedo()) return Result::fail ("There is no change to redo");
        return Result::ok();
    });
    addAction ("export_wav", "Export a WAV file inside the specified existing directory.",
        { { "path", ParameterType::string, "New WAV file path", true }, { "directory", ParameterType::string, "Existing allowed output directory", true } },
        [&session, &document] (const Json& args, std::string& result)
        {
            namespace fs = std::filesystem;
            if (auto check = checkExportWav (session, document, args); check.failed()) return check;
            const fs::path target = fs::u8path (args.at ("path").get<std::string>());
            const auto utf8 = target.u8string();
            const std::string targetUtf8 (reinterpret_cast<const char*> (utf8.data()), utf8.size());
            if (auto r = session.exportWav (engine::fileFromUtf8 (targetUtf8), {}); r.failed()) return r;
            result = "Exported " + target.string(); return Result::ok();
        }, [&session, &document] (const Json& args) { return checkExportWav (session, document, args); });

    if (projectActions.createNew)
        addAction ("new_project", "Create a new project when the current project has no unsaved changes.", {},
            [&document, action = projectActions.createNew] (const Json&, std::string& result)
            {
                if (document.hasUnsavedChanges()) return Result::fail ("Cannot create a project while there are unsaved changes");
                if (auto r = action(); r.failed()) return r;
                result = "Created a new project"; return Result::ok();
            }, [&document] (const Json&)
            {
                return document.hasUnsavedChanges()
                    ? Result::fail ("Cannot create a project while there are unsaved changes") : Result::ok();
            });
    if (projectActions.open)
        addAction ("open_project", "Open a project folder when the current project has no unsaved changes.",
            { { "path", ParameterType::string, "Project folder", true } },
            [&document, action = projectActions.open] (const Json& args, std::string& result)
            {
                if (document.hasUnsavedChanges()) return Result::fail ("Cannot open a project while there are unsaved changes");
                const auto path = std::filesystem::u8path (args.at ("path").get<std::string>());
                if (path.empty() || path.is_relative()) return Result::fail ("Project path must be absolute");
                if (auto r = action (path); r.failed()) return r;
                result = "Opened project"; return Result::ok();
            }, [&document] (const Json&)
            {
                return document.hasUnsavedChanges()
                    ? Result::fail ("Cannot open a project while there are unsaved changes") : Result::ok();
            });
    if (projectActions.save)
    {
        const auto checkSavePath = [&document] (const Json& args)
        {
            namespace fs = std::filesystem;
            if (! args.contains ("path")) return Result::ok();
            const auto value = args.at ("path").get<std::string>();
            const auto p = fs::u8path (value);
            if (p.empty()) return Result::ok();
            if (p.is_relative()) return Result::fail ("Project path must be absolute");
            if (document.getFolder() && p == *document.getFolder()) return Result::ok();
            auto effective = p;
            if (lowerAscii (effective.extension().string()) != ".aurora") effective += ".aurora";
            std::error_code ec;
            if (fs::exists (p, ec) || ec)
                return Result::fail ("Refusing to overwrite an existing project path");
            ec.clear();
            if (fs::exists (effective, ec) || ec)
                return Result::fail ("Refusing to overwrite an existing project path");
            return Result::ok();
        };
        addAction ("save_project", "Save to the current location or a new location that does not exist.",
            { { "path", ParameterType::string, "Optional new project folder", false } },
            [&document, action = projectActions.save, checkSavePath] (const Json& args, std::string& result)
            {
                std::optional<std::filesystem::path> path;
                if (auto r = checkSavePath (args); r.failed()) return r;
                if (args.contains ("path"))
                {
                    auto p = std::filesystem::u8path (args.at ("path").get<std::string>());
                    if (p.is_relative()) return Result::fail ("Project path must be absolute");
                    if (document.getFolder() && p == *document.getFolder()) p.clear();
                    if (! p.empty()) path = std::move (p);
                }
                if (auto r = action (path); r.failed()) return r;
                result = "Saved project"; return Result::ok();
            }, checkSavePath);
    }

    //==============================================================================
    {
        Tool t;
        t.spec.name = "get_project";
        t.spec.description = "Read the open project: name, tempo, time signature, master volume, the tracks (top to bottom) and the clips. While it plays, playhead_beat says where; written_until_beat of a track says how far there is something to play.";
        t.spec.modifiesProject = false;
        t.read = [&session, &document] (const Json&, Json& answer)
        {
            const auto& settings = document.getSettings();

            std::map<engine::TrackId, int> audioClips, midiClips;
            std::map<engine::TrackId, double> writtenUntil;
            for (const auto& c : session.getAudioClips())
            {
                ++audioClips[c.trackId];
                auto& until = writtenUntil[c.trackId];
                until = std::max (until, session.secondsToBeats (c.startSeconds + c.lengthSeconds));
            }
            for (const auto& c : session.getMidiClips())
            {
                ++midiClips[c.trackId];
                auto& until = writtenUntil[c.trackId];
                until = std::max (until, c.startBeat + c.lengthBeats);
            }

            Json tracks = Json::array();
            int number = 0;

            const auto allTracks = session.getAudioTracks();
            const auto outputName = [&allTracks] (engine::TrackId id)
            {
                for (const auto& t : allTracks)
                    if (id != 0 && t.trackId == id)
                        return t.name;
                return std::string ("Master");
            };
            const auto effectsOf = [&session] (engine::TrackId id)
            {
                Json effects = Json::array();
                for (const auto& fx : session.getTrackEffects (id))
                    effects.push_back ({ { "name", fx.name }, { "enabled", fx.enabled } });
                return effects;
            };

            for (const auto& track : allTracks)
                tracks.push_back ({ { "track", ++number },
                                    { "name", track.name },
                                    { "kind", track.instrument ? "instrument" : "audio" },
                                    { "instrument", track.instrumentPreset },
                                    { "muted", track.muted },
                                    { "solo", track.solo },
                                    { "volume_db", roundToHundredths (track.volumeDb) },
                                    { "pan", roundToHundredths (track.pan) },
                                    { "output", outputName (track.output) },
                                    { "effects", effectsOf (track.trackId) },
                                    { "audio_clips", audioClips[track.trackId] },
                                    { "midi_clips", midiClips[track.trackId] },
                                    { "written_until_beat", roundBeats (writtenUntil[track.trackId]) } });

            Json midiClipList = Json::array();
            for (const auto& clip : session.getMidiClips())
                midiClipList.push_back ({ { "clip_id", clip.clipId }, { "track", clip.trackIndex + 1 },
                                          { "start_beat", roundBeats (clip.startBeat) }, { "length_beats", roundBeats (clip.lengthBeats) },
                                          { "name", clip.name } });

            Json audioClipList = Json::array();
            for (const auto& clip : session.getAudioClips())
                audioClipList.push_back ({ { "clip_id", clip.clipId }, { "track", clip.trackIndex + 1 },
                                           { "start_beat", roundToHundredths (session.secondsToBeats (clip.startSeconds)) },
                                           { "end_beat", roundToHundredths (session.secondsToBeats (clip.startSeconds + clip.lengthSeconds)) },
                                           { "name", clip.name } });

            // Where the chords change: [beat, name, roman numeral].
            const auto chords = findProjectChords (session, settings);
            Json chordList = Json::array();
            for (const auto& c : chords.chords)
            {
                if (chordList.size() == 400) break;
                chordList.push_back (Json::array ({ roundToHundredths (c.startBeat), c.name, c.roman }));
            }

            answer = { { "name", settings.name },
                       { "unsaved_changes", document.hasUnsavedChanges() },
                       { "saved_before", document.getFolder().has_value() },
                       { "tempo_bpm", settings.tempoBpm },
                       { "time_signature", project::formatTimeSignature (settings.timeSignature) },
                       { "master_volume_db", roundToHundredths (session.getMasterVolumeDb()) },
                       { "length_seconds", roundToHundredths (session.getContentEndSeconds()) },
                       { "playing", session.isPlaying() },
                       { "playhead_beat", roundToHundredths (session.secondsToBeats (session.getPositionSeconds())) },
                       { "key", chords.key ? theory::keyName (chords.key->key) : std::string() },
                       { "chords", std::move (chordList) },
                       { "tracks", std::move (tracks) }, { "midi_clips", std::move (midiClipList) },
                       { "audio_clips", std::move (audioClipList) } };
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    //==============================================================================
    for (const bool volume : { true, false })
    {
        Tool t;
        t.spec.name = volume ? "set_track_volume" : "set_track_pan";
        t.spec.description = volume ? "Set one track's level in dB." : "Set one track's pan from -1 (left) to +1 (right).";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter(),
                              { volume ? "db" : "pan", ParameterType::number,
                                volume ? "Track level in dB" : "Pan position", true,
                                volume ? std::optional<double> (engine::EditSession::minTrackVolumeDb) : std::optional<double> (-1.0),
                                volume ? std::optional<double> (engine::EditSession::maxTrackVolumeDb) : std::optional<double> (1.0), {} } };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session, volume] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed()) return r;
            const auto value = static_cast<float> (args.at (volume ? "db" : "pan").get<double>());
            if (volume) command = std::make_unique<engine::SetTrackVolumeCommand> (session, track, value);
            else command = std::make_unique<engine::SetTrackPanCommand> (session, track, value);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "import_audio";
        t.spec.description = "Import an audio file as a clip on a new track.";
        t.spec.parameters = { { "path", ParameterType::string, "Path to an existing audio file", true, std::nullopt, std::nullopt, {} },
                              { "start_seconds", ParameterType::number, "Timeline start in seconds", false, 0.0, 100000000.0, {} } };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto path = args.at ("path").get<std::string>();
            if (path.empty()) return Result::fail ("Audio path must not be empty");
            const juce::File file (engine::fileFromUtf8 (path));
            const auto extension = lowerAscii (file.getFileExtension().toStdString());
            if (extension != ".wav" && extension != ".aif" && extension != ".aiff"
                && extension != ".flac" && extension != ".mp3" && extension != ".ogg")
                return Result::fail ("Unsupported audio file extension '" + extension
                                     + "'; supported extensions are .wav, .aif, .aiff, .flac, .mp3 and .ogg");
            if (! file.existsAsFile())
                return Result::fail ("Audio file does not exist: " + path);
            command = std::make_unique<engine::ImportAudioClipCommand> (session, engine::fileFromUtf8 (path),
                args.value ("start_seconds", 0.0));
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    //==============================================================================
    {
        Tool t;
        t.spec.name = "set_tempo";
        t.spec.description = "Set the project tempo in BPM, or change it by a number of BPM.";
        t.spec.parameters = { { "bpm", ParameterType::number, "New tempo", false, project::limits::minTempoBpm, project::limits::maxTempoBpm, {} },
                              { "change_bpm", ParameterType::number, "Change from the current tempo, e.g. -5", false, -1000.0, 1000.0, {} } };
        t.spec.oneOf = { { "bpm" }, { "change_bpm" } };
        t.makeCommand = [&document] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto bpm = absoluteOrChange (args, "bpm", "change_bpm", document.getSettings().tempoBpm,
                                               project::limits::minTempoBpm, project::limits::maxTempoBpm);
            command = std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(), bpm);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "set_time_signature";
        t.spec.description = "Set the time signature, e.g. 3/4 or 6/8.";
        t.spec.parameters = { { "numerator", ParameterType::integer, "Beats per bar", true, 1.0, static_cast<double> (project::limits::maxNumerator), {} },
                              { "denominator", ParameterType::integer, "Beat unit: 1, 2, 4, 8, 16 or 32", true, 1.0, 32.0, {} } };
        t.makeCommand = [&document] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const project::TimeSignature sig { args.at ("numerator").get<int>(), args.at ("denominator").get<int>() };
            command = std::make_unique<project::SetTimeSignatureCommand> (document.getSettingsForCommands(), sig);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "rename_project";
        t.spec.description = "Rename the project.";
        t.spec.parameters = { { "name", ParameterType::string, "New project name", true, std::nullopt, std::nullopt, {} } };
        t.makeCommand = [&document] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            command = std::make_unique<project::RenameProjectCommand> (document.getSettingsForCommands(), args.at ("name").get<std::string>());
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "set_master_volume";
        t.spec.description = "Set the master volume in dB (-60 to +6), or change it by some dB.";
        t.spec.parameters = { { "db", ParameterType::number, "New level in dB", false,
                                engine::EditSession::minMasterVolumeDb, engine::EditSession::maxMasterVolumeDb, {} },
                              { "change_db", ParameterType::number, "Change in dB, e.g. -3 for a bit quieter", false, -66.0, 66.0, {} } };
        t.spec.oneOf = { { "db" }, { "change_db" } };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto db = absoluteOrChange (args, "db", "change_db", session.getMasterVolumeDb(),
                                              engine::EditSession::minMasterVolumeDb, engine::EditSession::maxMasterVolumeDb);
            command = std::make_unique<engine::SetMasterVolumeCommand> (session, static_cast<float> (db));
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    //==============================================================================
    {
        Tool t;
        t.spec.name = "add_track";
        t.spec.description = "Add an empty track: \"audio\" for audio clips or \"instrument\" (built-in Piano) for MIDI.";
        t.spec.parameters = { { "kind", ParameterType::string, "audio or instrument (default audio)", false, std::nullopt, std::nullopt, { "audio", "instrument" } },
                              { "position", ParameterType::integer, "Where the new track goes, 1 = top (default: at the bottom)", false, 1.0, std::nullopt, {} } };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto kind = args.value ("kind", std::string ("audio")) == "instrument" ? engine::TrackKind::instrument
                                                                                          : engine::TrackKind::audio;
            const int index = args.contains ("position") && ! args.at ("position").is_null()
                                ? args.at ("position").get<int>() - 1
                                : -1;
            command = std::make_unique<engine::AddTrackCommand> (session, index, kind);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "set_instrument";
        t.spec.description = "Change a MIDI track to a built-in sound: piano, electric_piano, bass, pad, lead, pluck or drum_kit.";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter(),
                              { "instrument", ParameterType::string, "Built-in instrument preset", true,
                                std::nullopt, std::nullopt,
                                { "piano", "electric_piano", "bass", "pad", "lead", "pluck", "drum_kit" } } };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed())
                return r;

            const auto preset = engine::parseInstrumentPreset (args.at ("instrument").get<std::string>());
            if (! preset)
                return Result::fail ("Unknown built-in instrument");
            command = std::make_unique<engine::SetInstrumentCommand> (session, track, *preset);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "delete_track";
        t.spec.description = "Delete a track and all of its clips.";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter() };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed())
                return r;

            command = std::make_unique<engine::DeleteTrackCommand> (session, track);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "duplicate_clip";
        t.spec.description = "Repeat an audio or MIDI clip the requested number of times immediately after the original.";
        t.spec.parameters = { { "clip", ParameterType::integer, "Clip ID to repeat", false, 1.0, std::nullopt, {} },
                              trackNumberParameter(),
                              trackNameParameter(),
                              { "sequence", ParameterType::integer, "1-based clip position on the given track, ordered by start time", false, 1.0, std::nullopt, {} },
                              { "times", ParameterType::integer, "Number of extra copies (1 to 64)", true, 1.0, 64.0, {} } };
        t.spec.oneOf = { { "clip" }, { "track" }, { "track_name" } };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::ClipId clipId = 0;
            if (args.contains ("clip") && ! args.at ("clip").is_null())
            {
                if (args.contains ("sequence") && ! args.at ("sequence").is_null())
                    return Result::fail ("Give a clip ID or a track and sequence position, not both");
                clipId = static_cast<engine::ClipId> (args.at ("clip").get<std::uint64_t>());
            }
            else
            {
                engine::TrackId trackId = 0;
                if (auto r = resolveTrack (session, args, trackId); r.failed())
                    return r;

                std::vector<std::pair<double, engine::ClipId>> clips;
                for (const auto& clip : session.getAudioClips())
                    if (clip.trackId == trackId)
                        clips.emplace_back (clip.startSeconds, clip.clipId);
                for (const auto& clip : session.getMidiClips())
                    if (clip.trackId == trackId)
                        clips.emplace_back (clip.startSeconds, clip.clipId);
                std::sort (clips.begin(), clips.end(), [] (const auto& a, const auto& b)
                {
                    return a.first == b.first ? a.second < b.second : a.first < b.first;
                });

                const auto sequence = args.contains ("sequence") && ! args.at ("sequence").is_null()
                                          ? args.at ("sequence").get<int>() : 1;
                if (sequence < 1 || sequence > static_cast<int> (clips.size()))
                    return Result::fail ("That track has no clip at sequence position " + std::to_string (sequence));
                clipId = clips[(size_t) sequence - 1].second;
            }

            command = std::make_unique<engine::RepeatClipCommand> (session, clipId, args.at ("times").get<int>());
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    for (const auto flag : { engine::SetTrackFlagCommand::Flag::mute, engine::SetTrackFlagCommand::Flag::solo })
    {
        const bool mute = flag == engine::SetTrackFlagCommand::Flag::mute;
        const std::string valueName = mute ? "muted" : "solo";

        Tool t;
        t.spec.name = mute ? "set_track_mute" : "set_track_solo";
        t.spec.description = mute ? "Mute or unmute a track." : "Solo or unsolo a track (a soloed track silences the tracks that are not soloed).";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter(),
                              { valueName, ParameterType::boolean, mute ? "true = muted" : "true = soloed", true, std::nullopt, std::nullopt, {} } };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session, flag, valueName] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed())
                return r;

            command = std::make_unique<engine::SetTrackFlagCommand> (session, track, flag, args.at (valueName).get<bool>());
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "rename_track";
        t.spec.description = "Give a track another name, e.g. who plays what on it (\"GPT bass\").";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter(),
                              { "name", ParameterType::string, "The new name, 1 to 60 characters", true, std::nullopt, std::nullopt, {} } };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed()) return r;
            command = std::make_unique<engine::RenameTrackCommand> (session, track, args.at ("name").get<std::string>());
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    // MIDI clips and notes use the existing undoable engine commands. Times for
    // clips are project beats; note starts are relative to the clip content.
    {
        Tool t;
        t.spec.name = "add_midi_clip";
        t.spec.description = "Add an empty MIDI clip to an instrument track at a project beat position.";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter(),
                              { "start_beat", ParameterType::number, "Project beat where the clip starts", true, 0.0, 1000000.0, {} },
                              { "length_beats", ParameterType::number, "Clip length in beats", true, 0.001, 1000000.0, {} } };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed()) return r;
            if (! session.isInstrumentTrack (track)) return Result::fail ("MIDI clips require an instrument track");
            const auto start = args.at ("start_beat").get<double>();
            const auto length = args.at ("length_beats").get<double>();
            if (! std::isfinite (start) || ! std::isfinite (length)) return Result::fail ("Beat positions must be finite");
            command = std::make_unique<engine::CreateMidiClipCommand> (session, track, start, length);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    const auto noteParameters = []
    {
        return std::vector<ToolParameter> { { "clip_id", ParameterType::integer, "MIDI clip ID", true, 1.0, std::nullopt, {} },
            { "pitch", ParameterType::integer, "MIDI pitch (0-127)", true, 0.0, 127.0, {} },
            { "start_beat", ParameterType::number, "Beat offset from the clip content start", true, 0.0, 1000000.0, {} },
            { "length_beats", ParameterType::number, "Note length in beats", true, 0.001, 1000000.0, {} },
            { "velocity", ParameterType::integer, "MIDI velocity (1-127)", true, 1.0, 127.0, {} } };
    };
    {
        Tool t;
        t.spec.name = "add_notes";
        t.spec.description = "Add one MIDI note to a clip; the change is undoable.";
        t.spec.parameters = noteParameters();
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto clips = session.getMidiClips();
            const auto id = args.at ("clip_id").get<std::uint64_t>();
            const auto clip = std::find_if (clips.begin(), clips.end(), [id] (const auto& c) { return c.clipId == id; });
            if (clip == clips.end()) return Result::fail ("There is no MIDI clip with that ID");
            const auto start = args.at ("start_beat").get<double>();
            const auto length = args.at ("length_beats").get<double>();
            if (! std::isfinite (start) || ! std::isfinite (length)) return Result::fail ("Beat positions must be finite");
            if (start + length > clip->lengthBeats)
                return Result::fail ("The note ends after the MIDI clip length of "
                                     + std::to_string (clip->lengthBeats) + " beats");
            command = std::make_unique<engine::AddNotesCommand> (session, id, std::vector { engine::MidiNoteInfo {
                args.at ("pitch").get<int>(), start, length, args.at ("velocity").get<int>() } });
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }
    {
        Tool t;
        t.spec.name = "remove_notes";
        t.spec.description = "Remove one MIDI note matching pitch and start beat from a clip; the change is undoable.";
        t.spec.parameters = { { "clip_id", ParameterType::integer, "MIDI clip ID", true, 1.0, std::nullopt, {} },
                              { "pitch", ParameterType::integer, "MIDI pitch (0-127)", true, 0.0, 127.0, {} },
                              { "start_beat", ParameterType::number, "Beat offset from the clip content start", true, 0.0, 1000000.0, {} } };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto id = args.at ("clip_id").get<std::uint64_t>();
            const auto clips = session.getMidiClips();
            const auto it = std::find_if (clips.begin(), clips.end(), [id] (const auto& c) { return c.clipId == id; });
            if (it == clips.end()) return Result::fail ("There is no MIDI clip with that ID");
            command = std::make_unique<engine::DeleteNotesCommand> (session, id, std::vector { engine::MidiNoteInfo {
                args.at ("pitch").get<int>(), args.at ("start_beat").get<double>(), 1.0, 100 } });
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }
    {
        Tool t;
        t.spec.name = "get_clip_notes";
        t.spec.description = "Read a MIDI clip's notes with pitch, start, length and velocity. start_beat counts from the clip's start, project_beat from the start of the project.";
        t.spec.modifiesProject = false;
        t.spec.parameters = { { "clip_id", ParameterType::integer, "MIDI clip ID", true, 1.0, std::nullopt, {} } };
        t.read = [&session] (const Json& args, Json& answer)
        {
            const auto id = args.at ("clip_id").get<std::uint64_t>();
            const auto clips = session.getMidiClips();
            const auto it = std::find_if (clips.begin(), clips.end(), [id] (const auto& c) { return c.clipId == id; });
            if (it == clips.end()) return Result::fail ("There is no MIDI clip with that ID");
            answer = Json::array();
            for (const auto& n : it->notes) answer.push_back ({ { "pitch", n.pitch }, { "start_beat", roundBeats (n.startBeat) }, { "project_beat", roundBeats (it->startBeat + n.startBeat - it->contentStartBeat) },
                                                                         { "length_beats", roundBeats (n.lengthBeats) }, { "velocity", n.velocity } });
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    //==============================================================================
    // The whole band's notes at once, so an AI does not ask clip by clip.
    {
        Tool t;
        t.spec.name = "get_notes";
        t.spec.description = "Read the notes of all tracks (or one) between two project beats in one call: what everybody plays there. "
                             "Each note is [pitch, project_beat, length_beats, velocity].";
        t.spec.modifiesProject = false;
        t.spec.parameters = { { "from_beat", ParameterType::number, "Project beat to start at (default 0)", false, 0.0, 1000000.0, {} },
                              { "to_beat", ParameterType::number, "Project beat to stop before (default: 64 beats later)", false, 0.0, 1000000.0, {} },
                              trackNumberParameter() };
        t.read = [&session] (const Json& args, Json& answer)
        {
            constexpr int maxNotes = 2000;
            const auto from = args.value ("from_beat", 0.0);
            const auto to = args.value ("to_beat", from + 64.0);
            if (! (to > from)) return Result::fail ("to_beat must be after from_beat");
            const auto only = args.contains ("track") && ! args.at ("track").is_null() ? args.at ("track").get<int>() : 0;

            std::map<int, Json> notes;
            int count = 0;
            bool cut = false;
            for (const auto& clip : session.getMidiClips())
            {
                if (only != 0 && clip.trackIndex + 1 != only) continue;
                for (const auto& n : clip.notes)
                {
                    // Only what is heard: the part of the content the clip plays.
                    if (n.startBeat < clip.contentStartBeat || n.startBeat >= clip.contentEndBeat) continue;
                    const auto beat = clip.startBeat + n.startBeat - clip.contentStartBeat;
                    if (beat < from || beat >= to) continue;
                    if (++count > maxNotes) { cut = true; break; }
                    notes[clip.trackIndex].push_back (Json::array ({ n.pitch, roundBeats (beat), roundBeats (n.lengthBeats), n.velocity }));
                }
            }

            Json list = Json::array();
            const auto tracks = session.getAudioTracks();
            for (auto& [index, values] : notes)
                if (index >= 0 && index < static_cast<int> (tracks.size()))
                {
                    const auto& track = tracks[static_cast<std::size_t> (index)];
                    std::sort (values.begin(), values.end(), [] (const Json& a, const Json& b) { return a[1].get<double>() < b[1].get<double>(); });
                    list.push_back ({ { "track", index + 1 }, { "name", track.name }, { "instrument", track.instrumentPreset },
                                      { "muted", track.muted }, { "notes", std::move (values) } });
                }
            answer = { { "from_beat", from }, { "to_beat", to }, { "tracks", std::move (list) } };
            if (cut) answer["note"] = "Too many notes: only the first " + std::to_string (maxNotes) + " are here; ask for a shorter range";
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    // What the speakers just played, for those who cannot hear.
    {
        Tool t;
        t.spec.name = "listen_back";
        t.spec.description = "Hear the last seconds that were really played: loudness, clipping, how much is low, middle and high, left/right, "
                             "and the chords and tempo heard. Use it after playing to check how the mix sounds, not only what is written.";
        t.spec.modifiesProject = false;
        t.spec.parameters = { { "seconds", ParameterType::number, "How far back, 1-20 (default 8)", false, 1.0, 20.0, {} } };
        t.read = [&session] (const Json& args, Json& answer)
        {
            const auto sound = session.getEngineHost().getOutputHistory().read (args.value ("seconds", 8.0));
            const auto report = analysis::describeSound (sound.left, sound.right, sound.sampleRate);
            if (report.seconds < 0.25)
                return Result::fail ("Nothing was played yet. Start playback, then listen back.");
            if (report.silent)
                return Result::fail ("The last seconds were silent. Is it playing, and is something written there?");

            const auto share = [] (double v) { return static_cast<int> (std::lround (v * 100.0)); };
            Json steps = Json::array();
            for (const auto db : report.stepDb) steps.push_back (static_cast<int> (std::lround (std::max (db, -99.0))));
            answer = { { "seconds", roundToHundredths (report.seconds) },
                       { "loudness_db", roundToHundredths (report.loudnessDb) },
                       { "peak_db", roundToHundredths (report.peakDb) },
                       { "loudness_each_half_second", std::move (steps) },
                       { "energy_percent", { { "low_below_200hz", share (report.lowShare) }, { "middle", share (report.midShare) },
                                             { "high_above_2500hz", share (report.highShare) } } },
                       { "left_right_balance", roundToHundredths (report.balance) } };

            std::vector<float> mono (sound.left.size());
            for (std::size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (sound.left[i] + sound.right[i]);
            const auto heard = theory::analyseHarmony (mono.data(), mono.size(), sound.sampleRate);
            Json chords = Json::array();
            for (const auto& c : heard.chords)
                if (! c.noChord)
                    chords.push_back ({ { "from_seconds_ago", roundToHundredths (report.seconds - c.startSeconds) }, { "chord", c.name } });
            answer["chords_heard"] = std::move (chords);
            if (heard.key) answer["key_heard"] = theory::keyName (heard.key->key);
            if (heard.bpm > 0.0) answer["tempo_heard"] = std::round (heard.bpm);
            if (session.isPlaying())
            {
                const auto now = session.getPositionSeconds();
                answer["to_beat"] = roundToHundredths (session.secondsToBeats (now));
                answer["from_beat"] = roundToHundredths (session.secondsToBeats (std::max (0.0, now - report.seconds)));
            }

            Json hints = Json::array();
            if (report.clippedSamples > 0)      hints.push_back ("It clips: turn the master or the loudest tracks down");
            else if (report.peakDb < -24.0)     hints.push_back ("Very quiet");
            if (report.lowShare > 0.85)         hints.push_back ("Almost only low sounds: it may be muddy");
            if (report.midShare + report.highShare > 0.97 && report.loudnessDb > -50.0) hints.push_back ("Hardly any bass");
            if (std::abs (report.balance) > 0.5) hints.push_back (report.balance < 0.0 ? "Mostly on the left" : "Mostly on the right");
            answer["hints"] = std::move (hints);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    //==============================================================================
    // Arranging, for AI clients that write music: a whole part in one call, and clips by ID.
    {
        Tool t;
        t.spec.name = "write_midi_clip";
        t.spec.description = "Write a part: a new MIDI clip with all its notes on an instrument track. For a drum_kit track use General MIDI drum "
                             "pitches (36 kick, 38 snare, 42 closed hat, 46 open hat).";
        t.spec.parameters = { trackNumberParameter(), trackNameParameter(),
                              { "start_beat", ParameterType::number, "Project beat where the clip starts, 0 = the beginning", true, 0.0, 1000000.0, {} },
                              { "length_beats", ParameterType::number, "Clip length in beats", true, 0.0625, 1000000.0, {} },
                              { "notes", ParameterType::string, "Notes separated by spaces, each pitch:start:length or pitch:start:length:velocity; "
                                                                "start and length in beats from the clip's start, e.g. \"60:0:1 64:1:0.5:90\"", true, std::nullopt, std::nullopt, {} },
                              { "repeat_beats", ParameterType::number, "Length of the pattern in beats: write the notes of one pattern only and it is repeated "
                                                                       "until length_beats is full (default: no repeating)", false, 0.25, 1000000.0, {} },
                              { "name", ParameterType::string, "Clip name", false, std::nullopt, std::nullopt, {} } };
        t.spec.oneOf = trackOneOf;
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::TrackId track = 0;
            if (auto r = resolveTrack (session, args, track); r.failed()) return r;
            std::vector<engine::MidiNoteInfo> notes;
            if (auto r = parseNotes (args.at ("notes").get<std::string>(), notes); r.failed()) return r;
            if (args.contains ("repeat_beats") && ! args.at ("repeat_beats").is_null())
                if (auto r = repeatNotes (notes, args.at ("repeat_beats").get<double>(), args.at ("length_beats").get<double>()); r.failed()) return r;
            command = std::make_unique<WriteMidiClipCommand> (session, track, args.at ("start_beat").get<double>(),
                                                              args.at ("length_beats").get<double>(), args.value ("name", std::string ("MIDI")), std::move (notes));
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "silence_range";
        t.spec.description = "Make a stretch of the song silent: removes what plays between two project beats, on one track or, without a track, on all of them. "
                             "Everything before and after stays where it is, so a part stops and comes back in.";
        t.spec.parameters = { { "from_beat", ParameterType::number, "Project beat where the silence starts, 0 = the beginning", true, 0.0, 1000000.0, {} },
                              { "to_beat", ParameterType::number, "Project beat where it plays again", true, 0.0, 1000000.0, {} },
                              trackNumberParameter(), trackNameParameter() };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const auto from = args.at ("from_beat").get<double>(), to = args.at ("to_beat").get<double>();
            if (! (to > from)) return Result::fail ("to_beat must be after from_beat");
            const auto given = [&args] (const char* key) { return args.contains (key) && ! args.at (key).is_null(); };
            std::optional<engine::TrackId> only;
            if (given ("track") || given ("track_name"))
            {
                engine::TrackId track = 0;
                if (auto r = resolveTrack (session, args, track); r.failed()) return r;
                only = track;
            }
            command = std::make_unique<SilenceRangeCommand> (session, only, session.beatsToSeconds (from), session.beatsToSeconds (to));
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    const ToolParameter clipParameter { "clip_id", ParameterType::integer, "Clip ID from get_project (audio or MIDI)", true, 1.0, std::nullopt, {} };
    {
        Tool t;
        t.spec.name = "split_clip";
        t.spec.description = "Cut a clip in two at a project beat.";
        t.spec.parameters = { clipParameter, { "beat", ParameterType::number, "Project beat of the cut, inside the clip", true, 0.0, 1000000.0, {} } };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::ClipId id = 0; ClipPlace place;
            if (auto r = findClip (session, args, id, place); r.failed()) return r;
            command = std::make_unique<engine::SplitClipCommand> (session, id, session.beatsToSeconds (args.at ("beat").get<double>()));
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }
    {
        Tool t;
        t.spec.name = "move_clip";
        t.spec.description = "Move a clip to another beat, another track, or both.";
        t.spec.parameters = { clipParameter, { "start_beat", ParameterType::number, "New project beat where it starts (default: unchanged)", false, 0.0, 1000000.0, {} },
                              trackNumberParameter(), trackNameParameter() };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::ClipId id = 0; ClipPlace place;
            if (auto r = findClip (session, args, id, place); r.failed()) return r;
            const bool toTrack = args.contains ("track") || args.contains ("track_name"), toBeat = args.contains ("start_beat");
            if (! toTrack && ! toBeat) return Result::fail ("Give start_beat, a track, or both");
            if (toTrack)
                if (auto r = resolveTrack (session, args, place.track); r.failed()) return r;
            command = std::make_unique<engine::MoveClipCommand> (session, id, place.track,
                toBeat ? session.beatsToSeconds (args.at ("start_beat").get<double>()) : place.startSeconds);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }
    {
        Tool t;
        t.spec.name = "delete_clip";
        t.spec.description = "Delete one clip; the track stays.";
        t.spec.parameters = { clipParameter };
        t.makeCommand = [&session] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            engine::ClipId id = 0; ClipPlace place;
            if (auto r = findClip (session, args, id, place); r.failed()) return r;
            command = std::make_unique<engine::DeleteClipCommand> (session, id);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    //==============================================================================
    for (auto& t : tools)
        if (auto r = registry.add (std::move (t)); r.failed())
            return r;

    return Result::ok();
}

theory::SongChords findProjectChords (const engine::EditSession& session, const project::ProjectSettings& settings)
{
    const auto tracks = session.getAudioTracks();
    std::vector<theory::Note> notes;
    for (const auto& clip : session.getMidiClips())
    {
        if (clip.trackIndex < 0 || clip.trackIndex >= static_cast<int> (tracks.size()))
            continue;
        const auto& track = tracks[static_cast<std::size_t> (clip.trackIndex)];
        if (track.muted || engine::isDrums (engine::parseInstrumentPreset (track.instrumentPreset).value_or (engine::InstrumentPreset::piano)))
            continue;
        for (const auto& n : clip.notes)
        {
            const auto from = std::max (n.startBeat, clip.contentStartBeat), to = std::min (n.startBeat + n.lengthBeats, clip.contentEndBeat);
            if (to > from)
                notes.push_back ({ n.pitch, clip.startBeat + from - clip.contentStartBeat, to - from, n.velocity });
        }
    }
    const auto& time = settings.timeSignature;
    return theory::findSongChords (notes, time.numerator * 4.0 / std::max (1, time.denominator));
}

} // namespace aurora::agent
