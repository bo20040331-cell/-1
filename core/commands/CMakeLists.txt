# aurora_commands: the Command API. Every change to a project (from UI or,
# later, AI) is a Command executed through the CommandBus, so it is
# validated, undoable and observable. Plain C++20, no JUCE.

add_library(aurora_commands STATIC
    include/aurora/commands/Command.h
    include/aurora/commands/CommandBus.h
    src/CommandBus.cpp)
add_library(aurora::commands ALIAS aurora_commands)

target_include_directories(aurora_commands PUBLIC include)
target_link_libraries(aurora_commands PUBLIC aurora::foundation)
target_compile_features(aurora_commands PUBLIC cxx_std_20)
aurora_set_warnings(aurora_commands)
set_target_properties(aurora_commands PROPERTIES FOLDER "core")
