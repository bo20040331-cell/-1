// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/project/ProjectSettings.h"

namespace aurora::project
{

class ProjectDocument;

/** Changes the project tempo. Command name: "set_tempo". */
class SetTempoCommand final : public commands::Command
{
public:
    SetTempoCommand (ProjectSettings& target, double newTempoBpm);

    std::string getName() const override        { return "set_tempo"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    ProjectSettings& settings;
    double newTempo, oldTempo = 0.0;
};

/** Changes the time signature. Command name: "set_time_signature". */
class SetTimeSignatureCommand final : public commands::Command
{
public:
    SetTimeSignatureCommand (ProjectSettings& target, TimeSignature newSignature);

    std::string getName() const override        { return "set_time_signature"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    ProjectSettings& settings;
    TimeSignature newSignature, oldSignature;
};

/** Renames the project. Command name: "rename_project". */
class RenameProjectCommand final : public commands::Command
{
public:
    RenameProjectCommand (ProjectSettings& target, std::string newName);

    std::string getName() const override        { return "rename_project"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    ProjectSettings& settings;
    std::string newName, oldName;
};

/** Changes the cycle in project beats. Command name: "set_loop_range". */
class SetLoopRangeCommand final : public commands::Command
{
public:
    SetLoopRangeCommand (ProjectSettings& target, LoopRange newRange);

    std::string getName() const override        { return "set_loop_range"; }
    std::string getDescription() const override { return "Set Loop Range"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    ProjectSettings& settings;
    LoopRange newRange, oldRange;
    bool hadOldRange = false;
};

/** Persists the cycle switch without adding a project edit to Undo history. */
class SetLoopEnabledCommand final : public commands::Command
{
public:
    SetLoopEnabledCommand (ProjectDocument&, bool enabled);

    std::string getName() const override        { return "set_loop_enabled"; }
    std::string getDescription() const override { return enabled ? "Enable Loop" : "Disable Loop"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;
    bool shouldAddToHistory() const noexcept override { return false; }

private:
    ProjectDocument& document;
    bool enabled = false, oldEnabled = false;
};

} // namespace aurora::project
