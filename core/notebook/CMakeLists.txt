# aurora_notebook: what was looked up once and is worth keeping. Knows nothing
# about music, projects or brains. Plain C++20 + nlohmann/json, no files, no JUCE.
add_library(aurora_notebook STATIC
    include/aurora/notebook/Notebook.h
    src/Notebook.cpp)
add_library(aurora::notebook ALIAS aurora_notebook)
target_include_directories(aurora_notebook PUBLIC include)
target_link_libraries(aurora_notebook PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(aurora_notebook PUBLIC cxx_std_20)
aurora_set_warnings(aurora_notebook)
set_target_properties(aurora_notebook PROPERTIES FOLDER "core")
