// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/project/ProjectSettings.h"

namespace aurora::project
{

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

/** Replaces the tempo changes after the start (add, change, delete one or
    several at once). Command name: "set_tempo_changes". */
class SetTempoChangesCommand final : public commands::Command
{
public:
    SetTempoChangesCommand (ProjectSettings& target, std::vector<TempoChange> newChanges,
                            std::string description = "Change Tempo Changes");

    std::string getName() const override        { return "set_tempo_changes"; }
    std::string getDescription() const override { return description; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    ProjectSettings& settings;
    std::vector<TempoChange> newChanges, oldChanges;
    std::string description;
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

} // namespace aurora::project
