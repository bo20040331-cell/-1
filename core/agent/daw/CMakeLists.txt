# aurora_agent_daw: the agent's tools for a real AURORA project. Each
# modifying tool builds an existing command (project, track, mixer), so AI
# changes are validated and undone like any other change. Uses EditSession's
# API only; no Tracktion include (AGENTS.md §12). Needs AURORA_BUILD_APP.

add_library(aurora_agent_daw STATIC
    include/aurora/agent/DawTools.h
    include/aurora/agent/McpSocketServer.h
    include/aurora/agent/LocalModelStore.h
    include/aurora/agent/BrainClient.h
    include/aurora/agent/CloudModelClient.h
    include/aurora/agent/CloudUsageLedger.h
    src/DawTools.cpp
    src/McpSocketServer.cpp
    src/LocalModelStore.cpp
    src/BrainClient.cpp
    src/CloudModelClient.cpp
    src/CloudUsageLedger.cpp)
add_library(aurora::agent_daw ALIAS aurora_agent_daw)

target_include_directories(aurora_agent_daw PUBLIC include)
target_link_libraries(aurora_agent_daw PUBLIC
    aurora::agent
    aurora::engine
    aurora::theory)
target_compile_features(aurora_agent_daw PUBLIC cxx_std_20)
aurora_set_warnings(aurora_agent_daw)
set_target_properties(aurora_agent_daw PROPERTIES FOLDER "core")
