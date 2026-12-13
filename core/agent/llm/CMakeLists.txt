# aurora_agent_llm: the AI assistant's local language model (M6d), on
# llama.cpp (pinned in cmake/AuroraDependencies.cmake). Only this library
# includes llama.h; its public header has no llama.cpp type. Inference is
# blocking and runs on background threads only.

add_library(aurora_agent_llm STATIC
    include/aurora/agent/LocalLlmPlanner.h
    src/LocalLlmPlanner.cpp)
add_library(aurora::agent_llm ALIAS aurora_agent_llm)

target_include_directories(aurora_agent_llm PUBLIC include)
target_link_libraries(aurora_agent_llm
    PUBLIC  aurora::agent
    PRIVATE llama)
target_compile_definitions(aurora_agent_llm PUBLIC AURORA_HAS_LOCAL_LLM=1)
target_compile_features(aurora_agent_llm PUBLIC cxx_std_20)
aurora_set_warnings(aurora_agent_llm)
set_target_properties(aurora_agent_llm PROPERTIES FOLDER "core")
