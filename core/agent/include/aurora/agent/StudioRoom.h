// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>

namespace aurora::agent
{

/** What is said in the improvisation studio: the user and every connected AI
    app write into one conversation and all of them see it. Kept in memory
    only, never on disk. Message thread only. */
class StudioRoom
{
public:
    struct Message
    {
        std::uint64_t number = 0;   ///< 1, 2, 3, ...
        std::string from;           ///< the AI app's name; empty for the user
        std::string text;
        bool byUser = false;
    };

    static constexpr std::size_t maxMessages = 200, maxBytes = 2000;
    /** AIs may answer each other this often before the user has to say something:
        otherwise two of them could go on for ever, at the user's expense. */
    static constexpr int maxWithoutUser = 40;

    /** @return false if the text is empty, or too long */
    bool sayAsUser (const std::string& text);
    /** @return an empty string, or why it was not said */
    std::string sayAsAi (const std::string& name, const std::string& text);

    /** How often the AIs may still say something before the user has to. */
    int getRemaining() const noexcept                           { return maxWithoutUser - sinceUser; }

    const std::deque<Message>& getMessages() const noexcept     { return messages; }
    std::uint64_t getLastNumber() const noexcept                { return last; }

    /** Called after every new message. */
    std::function<void (const Message&)> onMessage;

private:
    void add (std::string from, std::string text, bool byUser);

    std::deque<Message> messages;
    std::uint64_t last = 0;
    int sinceUser = 0;
};

} // namespace aurora::agent
