// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

#include <string>

namespace aurora::engine
{

// Track effect commands (M4b). Like every content change they are refused
// while recording. Effects are identified by (track, effect id).

/** Adds a built-in effect (or, M4d, an external plug-in) with default settings to a track's chain.
    Command name: "add_effect". index -1 = at the end. Redo puts back the same
    effect (same id). */
class AddEffectCommand final : public commands::Command
{
public:
    AddEffectCommand (EditSession&, TrackId, EffectKind, int index = -1);

    /** M4d: an external effect plug-in, by PluginInfo::id. */
    AddEffectCommand (EditSession&, TrackId, std::string pluginId, int index = -1);

    std::string getName() const override         { return "add_effect"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The effect added by the last successful apply(). */
    EffectId getEffectId() const noexcept { return effectId; }

private:
    EditSession& session;
    TrackId trackId;
    EffectKind kind;
    std::string pluginId;
    int index;
    EffectId effectId = 0;
    EditItemSnapshot created;   ///< for redo
};

/** Removes an effect. Command name: "remove_effect". Undo puts it back in
    the same place with the same settings and id. */
class RemoveEffectCommand final : public commands::Command
{
public:
    RemoveEffectCommand (EditSession&, TrackId, EffectId);

    std::string getName() const override         { return "remove_effect"; }
    std::string getDescription() const override  { return "Remove Effect"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    EffectId effectId;
    EditItemSnapshot removed;
};

/** Sets one effect parameter. Command name: "set_effect_parameter". A knob
    drag runs one of these per movement inside a CommandBus transaction, so
    the drag is one undo step. */
class SetEffectParameterCommand final : public commands::Command
{
public:
    SetEffectParameterCommand (EditSession&, TrackId, EffectId, std::string parameterId, float value);

    std::string getName() const override         { return "set_effect_parameter"; }
    std::string getDescription() const override  { return "Change Effect Setting"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    EffectId effectId;
    std::string parameterId;
    float newValue, oldValue = 0.0f;
};

/** Bypasses or re-enables an effect. Command name: "set_effect_enabled". */
class SetEffectEnabledCommand final : public commands::Command
{
public:
    SetEffectEnabledCommand (EditSession&, TrackId, EffectId, bool enabled);

    std::string getName() const override         { return "set_effect_enabled"; }
    std::string getDescription() const override  { return enabled ? "Enable Effect" : "Bypass Effect"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    EffectId effectId;
    bool enabled, wasEnabled = true;
};

/** M4d: settings changed in a plug-in's own window. The plug-in has already
    changed, so this command only records the step: apply() (also on redo) puts
    the new state, revert() the old one. Command name: "set_plugin_state". */
class SetPluginStateCommand final : public commands::Command
{
public:
    SetPluginStateCommand (EditSession&, TrackId, EffectId, std::string oldState, std::string newState);

    std::string getName() const override         { return "set_plugin_state"; }
    std::string getDescription() const override  { return "Change Plug-in Settings"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    EffectId effectId;
    std::string oldState, newState;
};

} // namespace aurora::engine
