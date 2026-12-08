# aurora_project: project settings, the commands that change them, the
# .aurora/project.json format and the open document. Plain C++20, no JUCE.
# Track/clip content (the Tracktion Edit) is saved through the ProjectContent
# interface, implemented by core/engine, so this library stays JUCE-free.

add_library(aurora_project STATIC
    include/aurora/project/ProjectSettings.h
    include/aurora/project/ProjectCommands.h
    include/aurora/project/ProjectFile.h
    include/aurora/project/Autosave.h
    include/aurora/project/ProjectContent.h
    include/aurora/project/ProjectDocument.h
    src/ProjectSettings.cpp
    src/ProjectCommands.cpp
    src/ProjectFile.cpp
    src/ProjectDocument.cpp
    src/Autosave.cpp)
add_library(aurora::project ALIAS aurora_project)

target_include_directories(aurora_project PUBLIC include)
target_link_libraries(aurora_project
    PUBLIC  aurora::commands
    PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(aurora_project PUBLIC cxx_std_20)
aurora_set_warnings(aurora_project)
set_target_properties(aurora_project PROPERTIES FOLDER "core")
