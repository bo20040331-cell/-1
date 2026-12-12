// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/EffectCommands.h"

#include <cmath>
#include <optional>

namespace aurora::engine
{

using core::Result;

namespace
{
    Result notWhileRecording (const EditSession& session)
    {
        return session.isRecording() ? Result::fail ("Stop recording first") : Result::ok();
    }

    std::optional<EffectInfo> findEffect (const EditSession& session, TrackId track, EffectId effect)
    {
        for (auto& e : session.getTrackEffects (track))
            if (e.effectId == effect)
                return e;
        return std::nullopt;
    }

    std::optional<EffectParameterInfo> findParameter (const EffectInfo& effect, const std::string& id)
    {
        for (auto& p : effect.parameters)
            if (p.id == id)
                return p;
        return std::nullopt;
    }
}

//==============================================================================
AddEffectCommand::AddEffectCommand (EditSession& s, TrackId t, EffectKind k, int i)
    : session (s), trackId (t), kind (k), index (i)
{
}

AddEffectCommand::AddEffectCommand (EditSession& s, TrackId t, std::string plugin, int i)
    : session (s), trackId (t), kind (EffectKind::external), pluginId (std::move (plugin)), index (i)
{
}

std::string AddEffectCommand::getDescription() const
{
    if (kind == EffectKind::external)
    {
        const auto info = session.findKnownPlugin (pluginId);
        return "Add " + (info ? info->name : std::string ("Plug-in"));
    }
    return std::string ("Add ") + getEffectKindName (kind);
}

Result AddEffectCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (session.getTrackIndex (trackId) < 0)
        return Result::fail ("The track no longer exists");
    if (created.isEmpty() && (int) session.getTrackEffects (trackId).size() >= EditSession::maxEffectsPerTrack)
        return Result::fail ("A track can have at most 8 effects");
    if (created.isEmpty() && kind == EffectKind::external)
    {
        const auto info = session.findKnownPlugin (pluginId);
        if (! info)
            return Result::fail ("Unknown plug-in (scan for plug-ins first)");
        if (info->isInstrument)
            return Result::fail ("Instrument plug-ins are not supported yet");
    }
    return Result::ok();
}

Result AddEffectCommand::apply()
{
    if (! created.isEmpty())
        return session.restoreEffect (created);   // redo: the same effect

    if (auto r = kind == EffectKind::external ? session.insertPluginEffect (trackId, pluginId, index, effectId)
                                               : session.insertEffect (trackId, kind, index, effectId);
        r.failed())
        return r;

    created = session.snapshotEffect (trackId, effectId);
    return Result::ok();
}

void AddEffectCommand::revert()
{
    session.removeEffect (trackId, effectId);
}

//==============================================================================
RemoveEffectCommand::RemoveEffectCommand (EditSession& s, TrackId t, EffectId e)
    : session (s), trackId (t), effectId (e)
{
}

Result RemoveEffectCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    return findEffect (session, trackId, effectId) ? Result::ok() : Result::fail ("The effect no longer exists");
}

Result RemoveEffectCommand::apply()
{
    removed = session.snapshotEffect (trackId, effectId);
    if (removed.isEmpty() || ! session.removeEffect (trackId, effectId))
        return Result::fail ("The effect no longer exists");
    return Result::ok();
}

void RemoveEffectCommand::revert()
{
    (void) session.restoreEffect (removed);
}

//==============================================================================
SetEffectParameterCommand::SetEffectParameterCommand (EditSession& s, TrackId t, EffectId e, std::string p, float v)
    : session (s), trackId (t), effectId (e), parameterId (std::move (p)), newValue (v)
{
}

Result SetEffectParameterCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    const auto effect = findEffect (session, trackId, effectId);
    if (! effect)
        return Result::fail ("The effect no longer exists");
    const auto param = findParameter (*effect, parameterId);
    if (! param)
        return Result::fail ("The effect has no such setting");
    if (! std::isfinite (newValue) || newValue < param->minValue || newValue > param->maxValue)
        return Result::fail ("Value out of range");
    return Result::ok();
}

Result SetEffectParameterCommand::apply()
{
    if (auto effect = findEffect (session, trackId, effectId))
        if (auto param = findParameter (*effect, parameterId))
            oldValue = param->value;

    return session.setEffectParameter (trackId, effectId, parameterId, newValue);
}

void SetEffectParameterCommand::revert()
{
    (void) session.setEffectParameter (trackId, effectId, parameterId, oldValue);
}

//==============================================================================
SetEffectEnabledCommand::SetEffectEnabledCommand (EditSession& s, TrackId t, EffectId e, bool on)
    : session (s), trackId (t), effectId (e), enabled (on)
{
}

Result SetEffectEnabledCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    return findEffect (session, trackId, effectId) ? Result::ok() : Result::fail ("The effect no longer exists");
}

Result SetEffectEnabledCommand::apply()
{
    if (auto effect = findEffect (session, trackId, effectId))
        wasEnabled = effect->enabled;
    return session.setEffectEnabled (trackId, effectId, enabled);
}

void SetEffectEnabledCommand::revert()
{
    (void) session.setEffectEnabled (trackId, effectId, wasEnabled);
}

//==============================================================================
SetPluginStateCommand::SetPluginStateCommand (EditSession& s, TrackId t, EffectId e, std::string before, std::string after)
    : session (s), trackId (t), effectId (e), oldState (std::move (before)), newState (std::move (after))
{
}

Result SetPluginStateCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    const auto effect = findEffect (session, trackId, effectId);
    if (! effect || effect->kind != EffectKind::external)
        return Result::fail ("The plug-in no longer exists");
    if (oldState.empty() || newState.empty())
        return Result::fail ("No plug-in settings");
    return Result::ok();
}

Result SetPluginStateCommand::apply()
{
    if (session.getPluginState (trackId, effectId) == newState)
        return Result::ok();   // first run: the window already changed the plug-in
    return session.setPluginState (trackId, effectId, newState);
}

void SetPluginStateCommand::revert()
{
    (void) session.setPluginState (trackId, effectId, oldState);
}

} // namespace aurora::engine
