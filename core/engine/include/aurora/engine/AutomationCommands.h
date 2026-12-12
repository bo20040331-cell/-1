// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

#include <string>
#include <vector>

namespace aurora::engine
{

/** Replaces the automation curve of one parameter (M4c). Command name:
    "set_automation". An empty list removes the automation. Undo puts back
    the curve exactly as it was. Refused while recording. Adding, moving or
    deleting a point in the UI is one of these (one undo step). */
class SetAutomationCommand final : public commands::Command
{
public:
    SetAutomationCommand (EditSession&, TrackId, EffectId, std::string parameterId,
                          std::vector<AutomationPoint> points, std::string description = "Edit Automation");

    std::string getName() const override         { return "set_automation"; }
    std::string getDescription() const override  { return description; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    EffectId effectId;
    std::string parameterId;
    std::vector<AutomationPoint> points, before;
    std::string description;
};

} // namespace aurora::engine
