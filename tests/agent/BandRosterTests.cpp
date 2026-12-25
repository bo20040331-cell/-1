// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/BandRoster.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora::agent;

namespace
{
    std::vector<BandMember> band()
    {
        std::vector<BandMember> out;
        REQUIRE (parseBandRoster (R"({"members": [
            {"name": "GPT", "call": ["Codex"], "client": "codex-mcp-client", "program": ["a.exe", "b.exe"], "arguments": ["exec", "{prompt}"]},
            {"name": "Gemini", "program": "agy.exe", "arguments": ["-p", "{prompt}"]},
            {"name": "Magenta", "program": "python", "arguments": ["m.py"], "stays": true, "with_aurora": true, "with_aurora_arguments": ["m.py", "--wait"]},
            {"name": "Aurora 大腦", "call": ["大腦"], "program": "python", "stays": true, "brain": true}]})", out).wasOk());
        return out;
    }
    using Who = std::vector<std::size_t>;
}

TEST_CASE ("Band list: read, and refused when broken", "[agent][band]")
{
    const auto b = band();
    REQUIRE (b.size() == 4);
    CHECK (b[0].programs == std::vector<std::string> { "a.exe", "b.exe" });
    CHECK (b[0].client == "codex-mcp-client");
    CHECK_FALSE (b[0].stays);
    CHECK (b[2].withAurora);
    CHECK (b[3].brain);

    auto out = b;
    CHECK (parseBandRoster ("nonsense", out).failed());
    CHECK (parseBandRoster (R"({"members": [{"name": "X"}]})", out).failed());
    CHECK (out.size() == 4);
}

TEST_CASE ("Band list: who the user calls", "[agent][band]")
{
    const auto b = band();
    CHECK (whoIsCalled ("GPT，幫我寫一段貝斯", b) == Who { 0 });
    CHECK (whoIsCalled (" @codex 你在嗎", b) == Who { 0 });
    CHECK (whoIsCalled ("叫 gemini 和 GPT 過來", b) == Who { 0, 1 });
    CHECK (whoIsCalled ("Magenta 再來", b) == Who { 2 });
    CHECK (whoIsCalled ("大家都進來即興", b) == Who { 0, 1, 2, 3 });
    // Only talking about somebody, or to those who are there.
    CHECK (whoIsCalled ("剛剛 GPT 彈得不錯", b).empty());
    CHECK (whoIsCalled ("大家彈得不錯", b).empty());
    CHECK (whoIsCalled ("  ", b).empty());
}

TEST_CASE ("Band list: the words reach the program as one argument", "[agent][band]")
{
    const auto b = band();
    const auto args = bandArguments (b[0], "寫 \"貝斯\" & del *");
    REQUIRE (args.size() == 2);
    CHECK (args[0] == "exec");
    CHECK (bandArguments (b[2], "Magenta 來") == std::vector<std::string> { "m.py" });
    CHECK (bandArguments (b[2], "") == std::vector<std::string> { "m.py", "--wait" });
    CHECK (args[1].find ("寫 \"貝斯\" & del *") != std::string::npos);

    CHECK (windowsCommandLine ("C:\\a b\\x.exe", { "a b", "say \"hi\"", "end\\", "q\\\"" })
             == R"("C:\a b\x.exe" "a b" "say \"hi\"" "end\\" "q\\\"")");
}
