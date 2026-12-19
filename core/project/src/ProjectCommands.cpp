// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"

namespace aurora::project
{

using core::Result;

//==============================================================================
SetTempoCommand::SetTempoCommand (ProjectSettings& target, double tempo)
    : settings (target), newTempo (tempo) {}

std::string SetTempoCommand::getDescription() const  { return "Set Tempo to " + formatTempo (newTempo) + " BPM"; }
Result SetTempoCommand::validate() const             { return validateTempo (newTempo); }

Result SetTempoCommand::apply()
{
    oldTempo = settings.tempoBpm;
    settings.tempoBpm = newTempo;
    return Result::ok();
}

void SetTempoCommand::revert()                       { settings.tempoBpm = oldTempo; }

//==============================================================================
SetTimeSignatureCommand::SetTimeSignatureCommand (ProjectSettings& target, TimeSignature ts)
    : settings (target), newSignature (ts) {}

std::string SetTimeSignatureCommand::getDescription() const { return "Set Time Signature to " + formatTimeSignature (newSignature); }
Result SetTimeSignatureCommand::validate() const            { return validateTimeSignature (newSignature); }

Result SetTimeSignatureCommand::apply()
{
    oldSignature = settings.timeSignature;
    settings.timeSignature = newSignature;
    return Result::ok();
}

void SetTimeSignatureCommand::revert()                      { settings.timeSignature = oldSignature; }

//==============================================================================
RenameProjectCommand::RenameProjectCommand (ProjectSettings& target, std::string name)
    : settings (target), newName (std::move (name)) {}

std::string RenameProjectCommand::getDescription() const { return "Rename Project to \"" + newName + "\""; }
Result RenameProjectCommand::validate() const            { return validateName (newName); }

Result RenameProjectCommand::apply()
{
    oldName = settings.name;
    settings.name = newName;
    return Result::ok();
}

void RenameProjectCommand::revert()                      { settings.name = oldName; }

//==============================================================================
SetLoopRangeCommand::SetLoopRangeCommand (ProjectSettings& target, LoopRange range)
    : settings (target), newRange (range) {}

Result SetLoopRangeCommand::validate() const             { return validateLoopRange (newRange); }

Result SetLoopRangeCommand::apply()
{
    hadOldRange = settings.loopRange.has_value();
    if (hadOldRange)
        oldRange = *settings.loopRange;
    settings.loopRange = newRange;
    return Result::ok();
}

void SetLoopRangeCommand::revert()
{
    if (hadOldRange)
        settings.loopRange = oldRange;
    else
    {
        settings.loopRange.reset();
        settings.loopEnabled = false; // An enabled cycle cannot outlive its first range.
    }
}

//==============================================================================
SetLoopEnabledCommand::SetLoopEnabledCommand (ProjectDocument& target, bool on)
    : document (target), enabled (on) {}

Result SetLoopEnabledCommand::validate() const
{
    if (enabled && ! document.getSettings().loopRange)
        return Result::fail ("Set a loop range before enabling Cycle");
    return Result::ok();
}

Result SetLoopEnabledCommand::apply()
{
    oldEnabled = document.getSettings().loopEnabled;
    return document.setLoopEnabled (enabled);
}

void SetLoopEnabledCommand::revert()
{
    (void) document.setLoopEnabled (oldEnabled);
}

} // namespace aurora::project
