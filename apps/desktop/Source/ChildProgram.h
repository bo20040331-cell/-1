// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <string>
#include <vector>

namespace aurora::desktop
{

/** One running program of the user's, without a window. It and everything it
    starts end when this is deleted. Programs only, never a shell. */
class ChildProgram
{
public:
    /** The first of `programs` that exists: a path (relative to `folder`, may hold
        %LOCALAPPDATA% and the like, and one "*" for a version folder) or a name on
        the PATH. Not a file: none. */
    static juce::File find (const std::vector<std::string>& programs, const juce::File& folder);

    /** All it prints goes to `log` (Windows). nullptr: it could not be started. */
    static std::unique_ptr<ChildProgram> start (const juce::File& program, const std::vector<std::string>& arguments,
                                                const juce::File& folder, const juce::File& log);
    ~ChildProgram();

    bool isRunning() const;
    bool failed() const;

private:
    ChildProgram();
    struct Impl;
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE (ChildProgram)
};

} // namespace aurora::desktop
