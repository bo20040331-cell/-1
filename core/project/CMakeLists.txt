# aurora_project: project settings, the commands that change them, the
# .aurora/project.json format and the open document. Plain C++20, no JUCE.
# From M1 the track/clip content lives in a Tracktion Edit wrapped here.

add_library(aurora_project STATIC
    include/aurora/project/ProjectSettings.h
    include/aurora/project/ProjectCommands.h
    include/aurora/project/ProjectFile.h
    include/aurora/project/ProjectContent.h
    include/aurora/project/ProjectDocument.h
    src/ProjectSettings.cpp
    src/ProjectCommands.cpp
    src/ProjectFile.cpp
    src/ProjectDocument.cpp)
add_library(aurora::project ALIAS aurora_project)

target_include_directories(aurora_project PUBLIC include)
target_link_libraries(aurora_project
    PUBLIC  aurora::commands
    PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(aurora_project PUBLIC cxx_std_20)
aurora_set_warnings(aurora_project)
set_target_properties(aurora_project PROPERTIES FOLDER "core")
