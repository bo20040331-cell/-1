// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/LocalModelStore.h"

#include "aurora/agent/Sha256.h"

#include <mutex>
#include <thread>

namespace aurora::agent
{

using core::Result;

const LocalModelInfo& defaultLocalModel()
{
    static const LocalModelInfo info {
        "Qwen2.5 1.5B Instruct (Q4_K_M)",
        "qwen2.5-1.5b-instruct-q4_k_m.gguf",
        "https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/main/qwen2.5-1.5b-instruct-q4_k_m.gguf",
        "6a1a2eb6d15622bf3c96857206351ba97e1af16c30d7a74ee38970e434e9407e",
        1120000000,
        "Apache-2.0" };
    return info;
}

AssistantBrain readAssistantBrain (const juce::File& folder)
{
    AssistantBrain brain;
    const auto info = juce::JSON::parse (folder.getChildFile ("aurora-agent.json"));
    const auto file = [&] (const char* key)
    {
        // Plain names only: the file must not point outside its folder.
        const auto name = info.getProperty (key, {}).toString();
        return name.isNotEmpty() && name == juce::File::createLegalFileName (name) && ! name.startsWithChar ('.')
                 ? folder.getChildFile (name) : juce::File();
    };
    brain.name = info.getProperty ("name", "Aurora").toString().substring (0, 40);
    brain.base = file ("base");
    brain.adapter = file ("adapter");
    brain.systemPrompt = info.getProperty ("system_prompt", {}).toString().toStdString();
    return brain;
}

AssistantBrain findAssistantBrain()
{
    if (auto brain = readAssistantBrain (localModelFolder().getChildFile ("aurora-agent")); brain.isValid())
        return brain;
    return readAssistantBrain (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory()
                                   .getSiblingFile (juce::String::fromUTF8 ("Aurora小助手腦")));
}

juce::File localModelFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("AURORA")
               .getChildFile ("Models");
}

juce::File localModelFile (const LocalModelInfo& info)
{
    return localModelFolder().getChildFile (juce::String::fromUTF8 (info.fileName.c_str()));
}

namespace
{
    juce::File verifiedMarker (const juce::File& model)
    {
        return model.getSiblingFile (model.getFileName() + ".verified");
    }

    /** What the marker records: the checksum that matched and the file's size then. */
    juce::String markerText (const LocalModelInfo& info, const juce::File& model)
    {
        return juce::String::fromUTF8 (info.sha256.c_str()) + " " + juce::String (model.getSize());
    }
}

bool isLocalModelInstalled (const LocalModelInfo& info)
{
    return isLocalModelInstalledAt (info, localModelFile (info));
}

bool isLocalModelInstalledAt (const LocalModelInfo& info, const juce::File& model)
{
    // The marker is written only after the SHA-256 matched; a file put there
    // by hand, cut short or replaced (other size) does not count.
    const auto marker = verifiedMarker (model);
    return model.existsAsFile() && marker.existsAsFile()
        && marker.loadFileAsString().trim() == markerText (info, model);
}

void forgetLocalModel (const juce::File& model)
{
    verifiedMarker (model).deleteFile();
}

//==============================================================================
struct LocalModelDownload::State
{
    LocalModelInfo info;
    juce::File target;
    Post post;
    std::atomic<bool> cancelled { false };
    std::atomic<bool> running { false };
    std::atomic<bool> quiet { false };   ///< the owner is going away: report nothing more
    std::thread thread;

    std::mutex streamLock;
    juce::WebInputStream* stream = nullptr;   ///< while connecting/reading; cancel() interrupts it

    void cancelStream()
    {
        const std::lock_guard<std::mutex> l (streamLock);
        if (stream != nullptr)
            stream->cancel();   // makes a blocked connect or read return at once
    }

    void run (std::function<void (double)> onProgress, std::function<void (Result)> onFinished)
    {
        const auto partFile = target.getSiblingFile (target.getFileName() + ".part");
        const auto finish = [this, onFinished, partFile] (Result r)
        {
            if (r.failed())
                partFile.deleteFile();   // never leave a half file behind
            running = false;
            if (! quiet)
                post ([onFinished, r] { onFinished (r); });
        };

        const auto part = target.getSiblingFile (target.getFileName() + ".part");

        if (! target.getParentDirectory().createDirectory())
            return finish (Result::fail ("Could not create " + target.getParentDirectory().getFullPathName().toStdString()));

        part.deleteFile();

        const auto cancelledResult = [] { return Result::fail ("Download cancelled"); };

        const juce::URL url (juce::String::fromUTF8 (info.url.c_str()));
        juce::WebInputStream input (url, false);
        input.withConnectionTimeout (20000).withNumRedirectsToFollow (10);

        {
            const std::lock_guard<std::mutex> l (streamLock);
            stream = &input;
        }

        struct Forget
        {
            State& s;
            ~Forget() { const std::lock_guard<std::mutex> l (s.streamLock); s.stream = nullptr; }
        } forget { *this };

        if (cancelled)   // cancel() came before the stream was registered
            return finish (cancelledResult());

        const bool connected = input.connect (nullptr);
        const auto statusCode = input.getStatusCode();

        if (cancelled)
            return finish (cancelledResult());

        if (! connected || input.isError() || statusCode < 200 || statusCode >= 300)
            return finish (Result::fail ("Could not download the model (no connection, or the server said "
                                         + std::to_string (statusCode) + ")"));

        const auto total = input.getTotalLength();
        Sha256 hash;
        juce::int64 received = 0;

        Result failure = Result::ok();

        {
            // The output stream is closed at the end of this block, before the
            // .part file is renamed or deleted (Windows cannot do either while
            // it is open).
            juce::FileOutputStream output (part);

            if (! output.openedOk())
                return finish (Result::fail ("Could not write " + part.getFullPathName().toStdString()));

            std::vector<char> buffer (1 << 20);
            double lastReported = -1.0;

            for (;;)
            {
                if (cancelled)
                {
                    failure = cancelledResult();
                    break;
                }

                const auto n = input.read (buffer.data(), static_cast<int> (buffer.size()));

                if (cancelled)
                {
                    failure = cancelledResult();
                    break;
                }

                if (n < 0 || input.isError())
                {
                    failure = Result::fail ("The connection broke during the download; please try again");
                    break;
                }

                if (n == 0)
                {
                    if (input.isExhausted())
                        break;
                    continue;
                }

                hash.update (buffer.data(), static_cast<std::size_t> (n));
                if (! output.write (buffer.data(), static_cast<std::size_t> (n)))
                {
                    failure = Result::fail ("Could not write the model file (disk full?)");
                    break;
                }

                received += n;

                const auto progress = total > 0 ? static_cast<double> (received) / static_cast<double> (total) : -1.0;
                if (! quiet && (progress < 0.0 || progress - lastReported >= 0.005))
                {
                    lastReported = progress;
                    post ([onProgress, progress] { onProgress (progress); });
                }
            }

            output.flush();
            if (failure.wasOk() && output.getStatus().failed())
                failure = Result::fail ("Could not write the model file (disk full?)");
        }

        if (failure.failed())
            return finish (failure);

        if (total > 0 && received != total)
            return finish (Result::fail ("The download stopped early; please try again"));

        if (hash.finishHex() != info.sha256)
            return finish (Result::fail ("The downloaded file is damaged (checksum does not match); please try again"));

        forgetLocalModel (target);
        target.deleteFile();
        if (! part.moveFileTo (target))
            return finish (Result::fail ("Could not move the model into place"));

        if (! verifiedMarker (target).replaceWithText (markerText (info, target)))
            return finish (Result::fail ("Could not write " + verifiedMarker (target).getFullPathName().toStdString()));

        finish (Result::ok());
    }
};

LocalModelDownload::LocalModelDownload (LocalModelInfo info, juce::File target, Post post)
    : state (std::make_shared<State>())
{
    state->info = std::move (info);
    state->target = std::move (target);
    state->post = std::move (post);
}

LocalModelDownload::~LocalModelDownload()
{
    state->quiet = true;   // the callbacks may point at an owner that is going away
    cancel();
    if (state->thread.joinable())
        state->thread.join();
}

void LocalModelDownload::start (std::function<void (double)> onProgress, std::function<void (Result)> onFinished)
{
    if (state->running)
        return;

    if (state->thread.joinable())
        state->thread.join();

    state->cancelled = false;
    state->running = true;
    auto s = state;
    state->thread = std::thread ([s, onProgress, onFinished] { s->run (onProgress, onFinished); });
}

void LocalModelDownload::cancel()
{
    state->cancelled = true;
    state->cancelStream();
}

bool LocalModelDownload::isRunning() const
{
    return state->running;
}

} // namespace aurora::agent
