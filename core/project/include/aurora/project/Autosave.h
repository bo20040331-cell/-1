// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/project/ProjectDocument.h"

#include <filesystem>
#include <optional>
#include <string>

namespace aurora::project
{

/** One autosave slot: a folder holding a snapshot of the open project
    (project.json + the content snapshot) and recovery.json, which says which
    project folder the snapshot belongs to.

    The application writes the slot regularly while there are unsaved changes
    and discards it after saving or a normal quit. A slot that still exists at
    start-up means AURORA did not close normally; the user is offered to
    recover it. Message thread only. */
class Autosave
{
public:
    static constexpr const char* recoveryFileName = "recovery.json";

    explicit Autosave (std::filesystem::path slotFolder);

    const std::filesystem::path& getSlotFolder() const noexcept   { return slot; }

    /** Replaces the slot with a snapshot of the document. */
    core::Result write (const ProjectDocument&);

    /** True if there is a complete snapshot to recover. */
    bool hasRecovery() const;

    /** The project folder the snapshot was made from, if it had been saved. */
    std::optional<std::filesystem::path> getRecoveryOriginalFolder() const;

    /** Opens the snapshot into the document as unsaved work (see
        ProjectDocument::openRecovered). The slot is kept until discard(). */
    core::Result recover (ProjectDocument&) const;

    /** Deletes the slot. Safe to call when there is none. */
    void discard();

private:
    std::filesystem::path withSuffix (const char*) const;

    static bool isComplete (const std::filesystem::path& folder);

    /** The newest complete snapshot: the slot; or, if AURORA stopped while
        swapping in a new one, a finished "<slot>.tmp", else "<slot>.old". */
    std::optional<std::filesystem::path> findSnapshot() const;

    /** Moves the snapshot findSnapshot() would use back into the slot. */
    void repairInterruptedSwap();

    std::filesystem::path slot;
};

} // namespace aurora::project
