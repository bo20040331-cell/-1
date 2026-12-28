// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/LocalLlmPlanner.h"

#include "aurora/agent/AdapterAgent.h"
#include "aurora/agent/LlmPlanPrompt.h"

#include <llama.h>

#include <algorithm>
#include <mutex>
#include <thread>
#include <vector>

namespace aurora::agent
{

using core::Result;

namespace
{
    void initialiseBackendOnce()
    {
        static std::once_flag once;
        std::call_once (once, []
        {
            // llama.cpp logs a lot to stderr; AURORA only reports errors through Results.
            llama_log_set ([] (ggml_log_level, const char*, void*) {}, nullptr);
            llama_backend_init();
        });
    }

    struct ModelDeleter    { void operator() (llama_model* m) const   { llama_model_free (m); } };
    struct ContextDeleter  { void operator() (llama_context* c) const { llama_free (c); } };
    struct SamplerDeleter  { void operator() (llama_sampler* s) const { llama_sampler_free (s); } };
    struct BatchDeleter    { void operator() (llama_batch_ext* b) const { llama_batch_ext_free (b); } };
}

struct LocalLlmPlanner::Impl
{
    Options options;
    std::unique_ptr<llama_model, ModelDeleter> model;
    const llama_vocab* vocab = nullptr;
    llama_adapter_lora* adapter = nullptr;   // freed with the model

    Result tokenize (const std::string& text, std::vector<llama_token>& tokens) const
    {
        const auto needed = -llama_tokenize (vocab, text.c_str(), static_cast<int32_t> (text.size()), nullptr, 0, true, true);
        if (needed <= 0)
            return Result::fail ("Could not read the prompt into tokens");

        tokens.resize (static_cast<std::size_t> (needed));
        if (llama_tokenize (vocab, text.c_str(), static_cast<int32_t> (text.size()), tokens.data(), needed, true, true) < 0)
            return Result::fail ("Could not read the prompt into tokens");
        return Result::ok();
    }

    std::string piece (llama_token token) const
    {
        char buffer[256];
        const auto n = llama_token_to_piece (vocab, token, buffer, sizeof (buffer), 0, true);
        return n > 0 ? std::string (buffer, static_cast<std::size_t> (n)) : std::string();
    }
};

LocalLlmPlanner::LocalLlmPlanner() : impl (std::make_unique<Impl>()) {}
LocalLlmPlanner::~LocalLlmPlanner() = default;

Result LocalLlmPlanner::load (const std::filesystem::path& file, std::unique_ptr<LocalLlmPlanner>& out, Options options)
{
    initialiseBackendOnce();

    std::error_code ec;
    if (! std::filesystem::is_regular_file (file, ec))
        return Result::fail ("The local model file is missing");

    auto params = llama_model_default_params();
    params.vocab_only = options.vocabOnly;

    const auto path = file.u8string();
    std::unique_ptr<llama_model, ModelDeleter> model (llama_model_load_from_file (reinterpret_cast<const char*> (path.c_str()), params));

    if (model == nullptr)
        return Result::fail ("The local model file could not be loaded (damaged or not a GGUF model)");

    std::unique_ptr<LocalLlmPlanner> planner (new LocalLlmPlanner());
    if (! options.adapterFile.empty())
    {
        const auto adapterPath = options.adapterFile.u8string();
        planner->impl->adapter = llama_adapter_lora_init (model.get(), reinterpret_cast<const char*> (adapterPath.c_str()));
        if (planner->impl->adapter == nullptr)
            return Result::fail ("The assistant's adapter does not fit its model");
    }
    planner->impl->options = options;
    planner->impl->vocab = llama_model_get_vocab (model.get());
    planner->impl->model = std::move (model);
    out = std::move (planner);
    return Result::ok();
}

Result LocalLlmPlanner::checkGrammar (const ToolRegistry& tools) const
{
    const auto grammar = llm::buildPlanGrammar (tools);
    std::unique_ptr<llama_sampler, SamplerDeleter> sampler (llama_sampler_init_grammar (impl->vocab, grammar.c_str(), "root"));
    return sampler != nullptr ? Result::ok() : Result::fail ("The plan grammar does not parse");
}

Result LocalLlmPlanner::formatPrompt (const std::string& request, const ToolRegistry& tools, const Json& project, std::string& out) const
{
    const auto system = llm::buildSystemPrompt (tools, project);
    const llama_chat_message messages[] = { { "system", system.c_str() }, { "user", request.c_str() } };

    // The template stored in the model; "chatml" (Qwen's format) if it has none.
    const char* tmpl = llama_model_chat_template (impl->model.get(), nullptr);
    if (tmpl == nullptr)
        tmpl = "chatml";

    std::vector<char> buffer (system.size() * 2 + request.size() * 2 + 1024);
    auto n = llama_chat_apply_template (tmpl, messages, 2, true, buffer.data(), static_cast<int32_t> (buffer.size()));

    if (n > static_cast<int32_t> (buffer.size()))
    {
        buffer.resize (static_cast<std::size_t> (n));
        n = llama_chat_apply_template (tmpl, messages, 2, true, buffer.data(), static_cast<int32_t> (buffer.size()));
    }

    if (n < 0)
        return Result::fail ("The local model's chat template is not supported");

    out.assign (buffer.data(), static_cast<std::size_t> (n));
    return Result::ok();
}

Result LocalLlmPlanner::makePlan (const std::string& request, const ToolRegistry& tools, const Json& project,
                                  Plan& out, const std::atomic<bool>* cancel)
{
    auto& m = *impl;

    if (m.options.vocabOnly)
        return Result::fail ("This model was loaded without weights");

    const bool adapted = m.adapter != nullptr;
    std::string prompt;
    if (adapted)   // ChatML with the thinking part already closed, as it was trained
        prompt = "<|im_start|>system\n" + adapter::fillSystemPrompt (m.options.adapterPrompt, project)
               + "<|im_end|>\n<|im_start|>user\n" + request + "<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n";
    else if (auto r = formatPrompt (request, tools, project, prompt); r.failed())
        return r;

    std::vector<llama_token> tokens;
    if (auto r = m.tokenize (prompt, tokens); r.failed())
        return r;

    if (static_cast<int> (tokens.size()) + m.options.maxOutputTokens > m.options.contextTokens)
        return Result::fail ("The request and project are too long for the local model");

    auto contextParams = llama_context_default_params();
    contextParams.n_ctx = static_cast<uint32_t> (m.options.contextTokens);
    contextParams.n_batch = static_cast<uint32_t> (m.options.contextTokens);
    const auto cores = static_cast<int> (std::max (1u, std::thread::hardware_concurrency()));
    const auto threads = m.options.threads > 0 ? m.options.threads : std::clamp (cores / 2, 1, 8);
    contextParams.n_threads = threads;
    contextParams.n_threads_batch = threads;

    std::unique_ptr<llama_context, ContextDeleter> context (llama_init_from_model (m.model.get(), contextParams));
    if (context == nullptr)
        return Result::fail ("Not enough memory to run the local model");

    if (adapted)
    {
        float scale = 1.0f;
        if (llama_set_adapters_lora (context.get(), &m.adapter, 1, &scale) != 0)
            return Result::fail ("The assistant's adapter could not be used");
    }

    const auto grammar = adapted ? adapter::buildGrammar() : llm::buildPlanGrammar (tools);
    std::unique_ptr<llama_sampler, SamplerDeleter> sampler (llama_sampler_chain_init (llama_sampler_chain_default_params()));
    auto* grammarSampler = llama_sampler_init_grammar (m.vocab, grammar.c_str(), "root");
    if (grammarSampler == nullptr)
        return Result::fail ("The plan grammar does not parse");
    llama_sampler_chain_add (sampler.get(), grammarSampler);
    llama_sampler_chain_add (sampler.get(), llama_sampler_init_greedy());   // same request, same plan

    std::unique_ptr<llama_batch_ext, BatchDeleter> batch (llama_batch_ext_init (context.get()));

    const auto setTokens = [&batch] (const llama_token* t, int32_t count, llama_pos firstPos)
    {
        llama_batch_ext_clear (batch.get());
        for (int32_t i = 0; i < count; ++i)
        {
            const auto index = llama_batch_ext_add_token (batch.get(), 0, t[i]);
            const llama_pos pos = firstPos + i;
            llama_batch_ext_set_pos (batch.get(), index, &pos);
        }
        llama_batch_ext_set_output_logits (batch.get(), count - 1, true);
    };

    setTokens (tokens.data(), static_cast<int32_t> (tokens.size()), 0);
    llama_pos position = static_cast<llama_pos> (tokens.size());
    std::string answer;

    for (int produced = 0; produced < m.options.maxOutputTokens; ++produced)
    {
        if (cancel != nullptr && cancel->load())
            return Result::fail ("Cancelled");

        if (llama_process (context.get(), LLAMA_PROCESS_TYPE_DECODE, batch.get()) != 0)
            return Result::fail ("The local model stopped with an error");

        const auto token = llama_sampler_sample (sampler.get(), context.get(), -1);

        if (llama_vocab_is_eog (m.vocab, token))
            break;

        answer += m.piece (token);
        setTokens (&token, 1, position++);
    }

    return adapted ? adapter::toPlan (answer, request, tools, project, out)
                   : llm::parsePlanOutput (answer, request, out);
}

} // namespace aurora::agent
