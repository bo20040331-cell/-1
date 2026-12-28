// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/core/LaunchOptions.h"

#include <catch2/catch_test_macros.hpp>

using aurora::core::hasPlaytestAutoApproveArgument;

TEST_CASE ("playtest auto-approve is enabled only by its exact launch argument", "[core][launch]")
{
    CHECK_FALSE (hasPlaytestAutoApproveArgument ({}));
    CHECK_FALSE (hasPlaytestAutoApproveArgument ({ "AURORA.exe", "--other" }));
    CHECK_FALSE (hasPlaytestAutoApproveArgument ({ "AURORA.exe", "--playtest-auto-approve-extra" }));
    CHECK (hasPlaytestAutoApproveArgument ({ "AURORA.exe", "--playtest-auto-approve" }));
}
