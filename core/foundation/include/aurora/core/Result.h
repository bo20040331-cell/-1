// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <string>
#include <utility>

namespace aurora::core
{

/** Success, or failure with a human-readable reason. Used instead of
    exceptions at module boundaries (commands, file I/O, validation). */
class [[nodiscard]] Result
{
public:
    static Result ok()                          { return Result { {} }; }
    static Result fail (std::string message)    { return Result { message.empty() ? std::string ("Unknown error") : std::move (message) }; }

    bool wasOk() const noexcept                 { return error.empty(); }
    bool failed() const noexcept                { return ! error.empty(); }
    explicit operator bool() const noexcept     { return wasOk(); }

    /** Empty when the result is ok. */
    const std::string& getError() const noexcept { return error; }

private:
    explicit Result (std::string e) : error (std::move (e)) {}
    std::string error;
};

} // namespace aurora::core
