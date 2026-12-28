// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace aurora::notebook
{
struct Source { std::string title, url; };

/** One thing that was looked up. */
struct Note
{
    int id = 0;                     ///< given by the notebook
    std::string asked, text;        ///< the question, and what was found
    std::string date;               ///< the day it was looked up, "2026-12-28"
    std::string by;                 ///< who looked it up; such words are never teaching material
    std::vector<Source> sources;
};

/** Notes that the user can read and delete one by one. It learns nothing by itself:
    no model changes, whoever answers only gets the notes that fit the question.
    Keeps to one thread; the owner stores toJson() in a file. */
class Notebook
{
public:
    static constexpr std::size_t maxNotes = 500, maxText = 1500;

    /** The same question again replaces the older answer. A note without words or
        without a source is not kept. @return its id, or 0 */
    int add (Note);
    bool remove (int id);
    void clear() { notes.clear(); }
    /** Oldest first. */
    const std::vector<Note>& all() const noexcept { return notes; }

    /** The notes about what is asked, best first; none when nothing really fits. */
    std::vector<Note> find (const std::string& question, std::size_t atMost = 3) const;

    std::string toJson() const;
    /** @return false, with nothing changed, when this is no notebook */
    bool fromJson (const std::string&);

private:
    std::vector<Note> notes;
    int nextId = 1;
};
} // namespace aurora::notebook
