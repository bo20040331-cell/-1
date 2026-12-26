# aurora_foundation: plain C++20, no JUCE dependency, so it is fast to test.

configure_file(src/BuildInfoGenerated.h.in
               ${CMAKE_CURRENT_BINARY_DIR}/generated/aurora/core/BuildInfoGenerated.h
               @ONLY)

add_library(aurora_foundation STATIC
    include/aurora/core/BuildInfo.h
    include/aurora/core/LaunchOptions.h
    include/aurora/core/OwnSocket.h
    include/aurora/core/Result.h
    src/BuildInfo.cpp
    src/LaunchOptions.cpp
    src/OwnSocket.cpp)
add_library(aurora::foundation ALIAS aurora_foundation)

target_include_directories(aurora_foundation
    PUBLIC  include
    PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

target_compile_features(aurora_foundation PUBLIC cxx_std_20)
aurora_set_warnings(aurora_foundation)
set_target_properties(aurora_foundation PROPERTIES FOLDER "core")
