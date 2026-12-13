// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace aurora::agent
{

/** SHA-256 (FIPS 180-4), fed in pieces. Used to check a downloaded model
    file against its published hash (M6d). */
class Sha256
{
public:
    Sha256();

    void update (const void* data, std::size_t size);
    void update (std::string_view text)   { update (text.data(), text.size()); }

    /** Lower-case hex digest. Call once; the object is spent afterwards. */
    std::string finishHex();

    static std::string ofText (std::string_view text);

private:
    void processBlock (const std::uint8_t* block);

    std::array<std::uint32_t, 8> state;
    std::array<std::uint8_t, 64> buffer {};
    std::size_t bufferSize = 0;
    std::uint64_t totalBytes = 0;
};

} // namespace aurora::agent
