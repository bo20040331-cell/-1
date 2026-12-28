// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <string_view>
#include <vector>

namespace aurora::core
{

/** Returns true only when the exact playtest switch is present as an argument. */
bool hasPlaytestAutoApproveArgument (const std::vector<std::string_view>& arguments) noexcept;

} // namespace aurora::core
