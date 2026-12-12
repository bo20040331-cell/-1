// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/AutomationCommands.h"

#include <cmath>

namespace aurora::engine
{

using core::Result;

SetAutomationCommand::SetAutomationCommand (EditSession& s, TrackId t, EffectId e, std::string id,
                                            std::vector<AutomationPoint> p, std::string d)
    : session (s), trackId (t), effectId (e), parameterId (std::move (id)), points (std::move (p)), description (std::move (d))
{
}

Result SetAutomationCommand::validate() const
{
    if (session.isRecording())
        return Result::fail ("Stop recording first");

    const AutomationParameterInfo* info = nullptr;
    const auto params = session.getAutomatableParameters (trackId);
    for (const auto& p : params)
        if (p.effectId == effectId && p.id == parameterId)
            info = &p;
    if (info == nullptr)
        return Result::fail ("There is no such parameter to automate");
    if ((int) points.size() > EditSession::maxAutomationPoints)
        return Result::fail ("Too many automation points");

    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto& p = points[i];
        if (! std::isfinite (p.seconds) || p.seconds < 0.0 || ! std::isfinite (p.value)
             || p.value < info->minValue || p.value > info->maxValue)
            return Result::fail ("Invalid automation point");
        if (i > 0 && p.seconds < points[i - 1].seconds)
            return Result::fail ("Automation points must be in time order");
    }
    return Result::ok();
}

Result SetAutomationCommand::apply()
{
    before = session.getAutomation (trackId, effectId, parameterId);
    return session.setAutomation (trackId, effectId, parameterId, points);
}

void SetAutomationCommand::revert()
{
    (void) session.setAutomation (trackId, effectId, parameterId, before);
}

} // namespace aurora::engine
