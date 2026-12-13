# aurora-mcp: the small stdio program MCP clients (Claude Desktop, OpenCode,
# ...) start; it forwards MCP messages to the running AURORA over a local
# socket (M6c, docs/AI_AGENT.md). Plain C++20 + nlohmann/json + OS sockets,
# no JUCE, so it is built (and tested) even without AURORA_BUILD_APP.

find_package(Threads REQUIRED)

add_library(aurora_mcp_bridge STATIC
    Source/McpBridge.h
    Source/McpBridge.cpp)
add_library(aurora::mcp_bridge ALIAS aurora_mcp_bridge)

target_include_directories(aurora_mcp_bridge PUBLIC Source)
target_link_libraries(aurora_mcp_bridge
    PUBLIC  Threads::Threads
    PRIVATE nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(aurora_mcp_bridge PUBLIC ws2_32)
endif()
target_compile_features(aurora_mcp_bridge PUBLIC cxx_std_20)
aurora_set_warnings(aurora_mcp_bridge)
set_target_properties(aurora_mcp_bridge PROPERTIES FOLDER "apps")

add_executable(aurora_mcp Source/Main.cpp)
target_link_libraries(aurora_mcp PRIVATE aurora::mcp_bridge)
set_target_properties(aurora_mcp PROPERTIES OUTPUT_NAME "aurora-mcp" FOLDER "apps")
aurora_set_warnings(aurora_mcp)
