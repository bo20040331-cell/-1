# aurora_agent: the AI agent core (M6). Tool registry, plans, the
# approve-then-run flow over the CommandBus and the offline rule-based
# parser. Plain C++20 + nlohmann/json, no JUCE, so it is fast to test.
# The tools that touch a real project live in daw/ (aurora::agent_daw).

add_library(aurora_agent STATIC
    include/aurora/agent/ToolRegistry.h
    include/aurora/agent/Plan.h
    include/aurora/agent/Agent.h
    include/aurora/agent/RuleBasedIntentParser.h
    include/aurora/agent/McpServer.h
    include/aurora/agent/StudioRoom.h
    include/aurora/agent/Sha256.h
    include/aurora/agent/LlmPlanPrompt.h
    include/aurora/agent/AdapterAgent.h
    include/aurora/agent/BandRoster.h
    include/aurora/agent/BrainTalk.h
    include/aurora/agent/CloudModel.h
    include/aurora/agent/HelpKnowledge.h
    include/aurora/agent/OperationLog.h
    include/aurora/agent/PartWork.h
    include/aurora/agent/SmallTalk.h
    include/aurora/agent/StayConnected.h
    include/aurora/agent/WebLookup.h
    src/ToolRegistry.cpp
    src/Plan.cpp
    src/Agent.cpp
    src/RuleBasedIntentParser.cpp
    src/McpServer.cpp
    src/StudioRoom.cpp
    src/Sha256.cpp
    src/LlmPlanPrompt.cpp
    src/AdapterAgent.cpp
    src/BandRoster.cpp
    src/BrainTalk.cpp
    src/CloudModel.cpp
    src/HelpKnowledge.cpp
    src/OperationLog.cpp
    src/PartWork.cpp
    src/SmallTalk.cpp
    src/StayConnected.cpp
    src/WebLookup.cpp)
add_library(aurora::agent ALIAS aurora_agent)

target_include_directories(aurora_agent PUBLIC include)
target_link_libraries(aurora_agent PUBLIC
    aurora::commands
    aurora::theory
    nlohmann_json::nlohmann_json)
target_compile_features(aurora_agent PUBLIC cxx_std_20)
aurora_set_warnings(aurora_agent)
set_target_properties(aurora_agent PROPERTIES FOLDER "core")
