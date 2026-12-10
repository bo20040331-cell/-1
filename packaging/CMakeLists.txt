# AURORA packaging (M7a): Windows installer.
# SPDX-License-Identifier: AGPL-3.0-only
#
# `cmake --build --preset windows-release --target aurora_installer` builds
# build/windows-msvc/installer/AURORA-Setup-<version>-x64.exe.
# Needs Inno Setup 6 (https://jrsoftware.org/isinfo.php); without it the
# target is not created and a status message says so.

if(NOT WIN32)
    return()
endif()

set(_aurora_pf86 "ProgramFiles(x86)")
find_program(AURORA_ISCC
    NAMES ISCC iscc
    HINTS
        "$ENV{${_aurora_pf86}}/Inno Setup 6"
        "$ENV{ProgramFiles}/Inno Setup 6"
        "$ENV{LOCALAPPDATA}/Programs/Inno Setup 6"
    DOC "Inno Setup 6 command-line compiler (ISCC.exe)")

if(NOT AURORA_ISCC)
    message(STATUS "AURORA: Inno Setup 6 not found - the aurora_installer target is not available")
    return()
endif()

message(STATUS "AURORA: installer compiler ${AURORA_ISCC}")

set(_aurora_installer_dir "${CMAKE_BINARY_DIR}/installer")
set(_aurora_source_info "${_aurora_installer_dir}/SOURCE.txt")
set(_aurora_iss "${CMAKE_CURRENT_SOURCE_DIR}/windows/AURORA.iss")

add_custom_target(aurora_installer
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_aurora_installer_dir}"
    COMMAND "${CMAKE_COMMAND}"
        "-DREPO_ROOT=${PROJECT_SOURCE_DIR}"
        "-DAPP_VERSION=${PROJECT_VERSION}"
        "-DOUTPUT=${_aurora_source_info}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/windows/WriteSourceInfo.cmake"
    COMMAND "${AURORA_ISCC}" /Q
        "/DAppVersion=${PROJECT_VERSION}"
        "/DAppExe=$<SHELL_PATH:$<TARGET_FILE:AuroraDesktop>>"
        "/DRepoRoot=$<SHELL_PATH:${PROJECT_SOURCE_DIR}>"
        "/DSourceInfo=$<SHELL_PATH:${_aurora_source_info}>"
        "/DOutputDir=$<SHELL_PATH:${_aurora_installer_dir}>"
        "$<SHELL_PATH:${_aurora_iss}>"
    SOURCES "${_aurora_iss}" windows/WriteSourceInfo.cmake windows/test-installer.ps1
    COMMENT "Building the AURORA Windows installer"
    VERBATIM)

add_dependencies(aurora_installer AuroraDesktop)
set_target_properties(aurora_installer PROPERTIES FOLDER "packaging")
