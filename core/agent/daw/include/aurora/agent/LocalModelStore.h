// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace aurora::agent
{

/** A language model file AURORA can download for the assistant (M6d). */
struct LocalModelInfo
{
    std::string name;          ///< shown to the user
    std::string fileName;      ///< under localModelFolder()
    std::string url;           ///< HTTPS download
    std::string sha256;        ///< lower-case hex of the whole file
    juce::int64 approxBytes = 0;
    std::string licence;       ///< must be AGPL-compatible (docs/THIRD_PARTY_LICENSES.md)
};

/** Qwen2.5-1.5B-Instruct, Q4_K_M GGUF (Apache-2.0), from Qwen's own Hugging Face repository. */
const LocalModelInfo& defaultLocalModel();

/** The project's own small assistant (AdapterAgent.h): a folder holding
    aurora-agent.json {"name", "base", "adapter", "system_prompt"} and the two
    GGUF files it names. The user puts it there; AURORA never downloads or
    uploads it, and it is not part of this repository. */
struct AssistantBrain
{
    juce::String name;
    juce::File base, adapter;
    std::string systemPrompt;

    bool isValid() const { return base.existsAsFile() && adapter.existsAsFile() && ! systemPrompt.empty(); }
};

/** Reads one folder; invalid if the file or one of the models is missing. */
AssistantBrain readAssistantBrain (const juce::File& folder);

/** Looks in localModelFolder()/aurora-agent, then for "Aurora小助手腦" next to
    the program's folder. */
AssistantBrain findAssistantBrain();

/** <user app data>/AURORA/Models */
juce::File localModelFolder();

/** Where the model lives once downloaded and checked. The file only exists
    there after its SHA-256 matched (a download in progress is "<name>.part"). */
juce::File localModelFile (const LocalModelInfo&);

/** True when the model file is there AND "<file>.verified" (written only after
    the SHA-256 matched) still matches its checksum and size. A file copied
    there by hand, cut short or replaced does not count, so the Download
    button comes back. Checking does not read the 1 GB file. */
bool isLocalModelInstalled (const LocalModelInfo&);
bool isLocalModelInstalledAt (const LocalModelInfo&, const juce::File& modelFile);

/** Drops the "verified" mark (e.g. the model failed to load), so the user is
    offered the download again. The file itself is kept until it is replaced. */
void forgetLocalModel (const juce::File& modelFile);

/** Downloads a model on its own thread: to "<file>.part", hashing as it goes,
    then renames it into place only if the SHA-256 matches. Progress and the
    end result are reported through `post` (the app passes
    MessageManager::callAsync), never on the download thread itself.
    Any failure or cancel removes the .part file. cancel() interrupts a
    blocked connect or read (WebInputStream::cancel), so destroying it (which
    cancels, reports nothing more, and waits for the thread) returns quickly. */
class LocalModelDownload
{
public:
    using Post = std::function<void (std::function<void()>)>;

    LocalModelDownload (LocalModelInfo, juce::File target, Post);
    ~LocalModelDownload();

    /** progress: 0..1, or -1 when the size is unknown. finished: once, with ok or the reason. */
    void start (std::function<void (double progress)> onProgress, std::function<void (core::Result)> onFinished);
    void cancel();
    bool isRunning() const;

private:
    struct State;
    std::shared_ptr<State> state;
};

} // namespace aurora::agent
