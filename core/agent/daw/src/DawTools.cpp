// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/DawTools.h"

#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/MixerCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/project/ProjectCommands.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace aurora::agent
{

using core::Result;

namespace
{
    class SetMetronomeCommand final : public commands::Command
    {
    public:
        SetMetronomeCommand (engine::EditSession& s, std::optional<bool> on, std::optional<float> gain,
                             std::function<Result (const engine::MetronomeSettings&)> changed)
            : session (s), requestedEnabled (on), requestedGainDb (gain), onChanged (std::move (changed)) {}

        std::string getName() const override { return "set_metronome"; }
        std::string getDescription() const override
        {
            if (requestedGainDb)
                return "Set Metronome Level";
            return requestedEnabled.value_or (false) ? "Enable Metronome" : "Disable Metronome";
        }
        Result validate() const override
        {
            auto settings = session.getMetronomeSettings();
            if (requestedEnabled) settings.enabled = *requestedEnabled;
            if (requestedGainDb) settings.gainDb = *requestedGainDb;
            return engine::validateMetronomeSettings (settings);
        }
        Result apply() override
        {
            oldSettings = session.getMetronomeSettings();
            auto settings = oldSettings;
            if (requestedEnabled) settings.enabled = *requestedEnabled;
            if (requestedGainDb) settings.gainDb = *requestedGainDb;
            return change (settings);
        }
        void revert() override {} // Preferences are not in project Undo history.
        void revertForRollback() override { (void) change (oldSettings); }
        bool shouldAddToHistory() const noexcept override { return false; }

    private:
        Result change (const engine::MetronomeSettings& settings)
        {
            if (onChanged)
                return onChanged (settings);
            return session.setMetronomeSettings (settings);
        }

        engine::EditSession& session;
        std::optional<bool> requestedEnabled;
        std::optional<float> requestedGainDb;
        engine::MetronomeSettings oldSettings;
        std::function<Result (const engine::MetronomeSettings&)> onChanged;
    };

    class SetLoopCommand final : public commands::Command
    {
    public:
        SetLoopCommand (engine::EditSession& s, project::ProjectDocument& d,
                        std::optional<project::LoopRange> range, std::optional<bool> on)
            : session (s), document (d), requestedRange (range), requestedEnabled (on) {}

        std::string getName() const override { return "set_loop_range"; }
        std::string getDescription() const override { return "Set Cycle"; }
        Result validate() const override
        {
            if (requestedRange)
                if (auto r = project::validateLoopRange (*requestedRange); r.failed())
                    return r;
            const bool enable = requestedEnabled.value_or (requestedRange.has_value() || document.getSettings().loopEnabled);
            if (enable && ! (requestedRange || document.getSettings().loopRange))
                return Result::fail ("Set a cycle range before enabling Cycle");
            return Result::ok();
        }
        Result apply() override
        {
            auto& settings = document.getSettingsForCommands();
            oldRange = settings.loopRange;
            oldEnabled = settings.loopEnabled;
            if (requestedRange)
            {
                rangeCommand = std::make_unique<project::SetLoopRangeCommand> (settings, *requestedRange);
                if (auto r = rangeCommand->validate(); r.failed())
                    return r;
                if (auto r = rangeCommand->apply(); r.failed())
                    return r;
            }
            const bool enable = requestedEnabled.value_or (requestedRange.has_value() || settings.loopEnabled);
            return document.setLoopEnabled (enable);
        }
        void revert() override
        {
            if (rangeCommand)
                rangeCommand->revert();
            (void) document.setLoopEnabled (oldEnabled);
        }
        void revertForRollback() override { revert(); }
        bool shouldAddToHistory() const noexcept override { return true; }

    private:
        engine::EditSession& session;
        project::ProjectDocument& document;
        std::optional<project::LoopRange> requestedRange, oldRange;
        std::optional<bool> requestedEnabled;
        bool oldEnabled = false;
        std::unique_ptr<project::SetLoopRangeCommand> rangeCommand;
    };

    /** Readable numbers for AI clients: the engine stores gains as floats, so 0 dB can read back as -2.4e-7. */
    double roundToHundredths (double value)
    {
        const auto r = std::round (value * 100.0) / 100.0;
        return r == 0.0 ? 0.0 : r;   // no "-0"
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

Result registerDawTools (ToolRegistry& registry, engine::EditSession& session, project::ProjectDocument& document,
                         std::function<Result (const engine::MetronomeSettings&)> onSetMetronomeSettings)
{
    std::vector<Tool> tools;

    //==============================================================================
    {
        Tool t;
        t.spec.name = "get_project";
        t.spec.description = "Read the open project: name, tempo, time signature, master volume and the tracks (top to bottom).";
        t.spec.modifiesProject = false;
        t.read = [&session, &document] (const Json&, Json& answer)
        {
            const auto& settings = document.getSettings();

            std::map<engine::TrackId, int> audioClips, midiClips;
            for (const auto& c : session.getAudioClips())
                ++audioClips[c.trackId];
            for (const auto& c : session.getMidiClips())
                ++midiClips[c.trackId];

            Json tracks = Json::array();
            int number = 0;

            for (const auto& track : session.getAudioTracks())
                tracks.push_back ({ { "track", ++number },
                                    { "name", track.name },
                                    { "kind", track.instrument ? "instrument" : "audio" },
                                    { "instrument", track.instrumentPreset },
                                    { "muted", track.muted },
                                    { "solo", track.solo },
                                    { "audio_clips", audioClips[track.trackId] },
                                    { "midi_clips", midiClips[track.trackId] } });

            answer = { { "name", settings.name },
                       { "tempo_bpm", settings.tempoBpm },
                       { "time_signature", project::formatTimeSignature (settings.timeSignature) },
                       { "master_volume_db", roundToHundredths (session.getMasterVolumeDb()) },
                       { "metronome_enabled", session.getMetronomeSettings().enabled },
                       { "cycle_enabled", settings.loopEnabled },
                       { "length_seconds", roundToHundredths (session.getContentEndSeconds()) },
                       { "tracks", std::move (tracks) } };
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "set_metronome";
        t.spec.description = "Turn the application metronome on or off, or set its level from -13.98 to 0 dB. These are application preferences, not project edits.";
        t.spec.parameters = { { "enabled", ParameterType::boolean, "true = on, false = off", false, std::nullopt, std::nullopt, {} },
                              { "gain_db", ParameterType::number, "Click level in dB (-13.98 to 0)", false,
                                engine::minimumMetronomeGainDb, engine::maximumMetronomeGainDb, {} } };
        t.makeCommand = [&session, callback = std::move (onSetMetronomeSettings)] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            std::optional<bool> enabled;
            std::optional<float> gainDb;
            if (args.contains ("enabled") && ! args.at ("enabled").is_null())
                enabled = args.at ("enabled").get<bool>();
            if (args.contains ("gain_db") && ! args.at ("gain_db").is_null())
                gainDb = args.at ("gain_db").get<float>();
            if (! enabled && ! gainDb)
                return Result::fail ("Give an enabled value or gain_db");

            command = std::make_unique<SetMetronomeCommand> (session, enabled, gainDb, callback);
            return Result::ok();
        };
        tools.push_back (std::move (t));
    }

    {
        Tool t;
        t.spec.name = "set_loop";
        t.spec.description = "Set the cycle range by inclusive bar numbers and optionally enable or disable cycle playback.";
        t.spec.parameters = { { "start_bar", ParameterType::integer, "First bar, counting from 1", false, 1.0, std::nullopt, {} },
                              { "end_bar", ParameterType::integer, "Last bar, inclusive", false, 1.0, std::nullopt, {} },
                              { "enabled", ParameterType::boolean, "true = cycle on, false = cycle off (range only defaults on)", false, std::nullopt, std::nullopt, {} } };
        t.makeCommand = [&session, &document] (const Json& args, std::unique_ptr<commands::Command>& command)
        {
            const bool hasStart = args.contains ("start_bar") && ! args.at ("start_bar").is_null();
            const bool hasEnd = args.contains ("end_bar") && ! args.at ("end_bar").is_null();
            if (hasStart != hasEnd)
                return Result::fail ("Give both start_bar and end_bar");
            if (! hasStart && (! args.contains ("enabled") || args.at ("enabled").is_null()))
                return Result::fail ("Give a bar range or an enabled value");

            std::optional<project::LoopRange> range;
            if (hasStart)
            {
                const auto first = args.at ("start_bar").get<int>();
                const auto last = args.at ("end_bar").get<int>();
                if (first < 1 || last < first)
                    return Result::fail ("Cycle bars must be positive and end_bar must not precede start_bar");
                const auto& signature = document.getSettings().timeSignature;
                const auto beatsPerBar = signature.numerator * 4.0 / std::max (1, signature.denominator);
                range = project::LoopRange { (first - 1) * beatsPerBar, last * beatsPerBar };
            }
            const auto enabled = args.contains ("enabled") && ! args.at ("enabled").is_null()
                                   ? std::optional<bool> (args.at ("enabled").get<bool>()) : std::nullopt;
            command = std::make_unique<SetLoopCommand> (session, document, range, enabled);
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

    //==============================================================================
    for (auto& t : tools)
        if (auto r = registry.add (std::move (t)); r.failed())
            return r;

    return Result::ok();
}

} // namespace aurora::agent
