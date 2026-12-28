// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/core/LaunchOptions.h"

#include <algorithm>

namespace aurora::core
{

bool hasPlaytestAutoApproveArgument (const std::vector<std::string_view>& arguments) noexcept
{
    constexpr std::string_view option = "--playtest-auto-approve";
    return std::find (arguments.begin(), arguments.end(), option) != arguments.end();
}

} // namespace aurora::core
