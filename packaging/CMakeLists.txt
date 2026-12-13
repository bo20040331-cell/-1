# AURORA packaging: Windows installer (M7a) and macOS disk image (M7b).
# SPDX-License-Identifier: AGPL-3.0-only
#
# Windows: `cmake --build --preset windows-release --target aurora_installer`
#   builds build/windows-msvc/installer/AURORA-Setup-<version>-x64.exe.
#   Needs Inno Setup 6 (https://jrsoftware.org/isinfo.php); without it the
#   target is not created and a status message says so.
# macOS: `cmake --build --preset macos --target aurora_macos_dmg` builds
#   build/macos/installer/AURORA-<version>-macOS-arm64.dmg (ad-hoc signed,
#   not notarized). Only built in CI; nobody on the project has a Mac.

set(_aurora_installer_dir "${CMAKE_BINARY_DIR}/installer")
set(_aurora_source_info "${_aurora_installer_dir}/SOURCE.txt")

if(APPLE)
    add_custom_target(aurora_macos_dmg
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_aurora_installer_dir}"
        COMMAND "${CMAKE_COMMAND}"
            "-DREPO_ROOT=${PROJECT_SOURCE_DIR}"
            "-DAPP_VERSION=${PROJECT_VERSION}"
            "-DOUTPUT=${_aurora_source_info}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/WriteSourceInfo.cmake"
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/macos/make-dmg.sh"
            "$<TARGET_BUNDLE_DIR:AuroraDesktop>"
            "${PROJECT_VERSION}"
            "${PROJECT_SOURCE_DIR}"
            "${_aurora_source_info}"
            "${_aurora_installer_dir}"
        SOURCES macos/make-dmg.sh WriteSourceInfo.cmake
        COMMENT "Building the AURORA macOS disk image"
        VERBATIM)
    add_dependencies(aurora_macos_dmg AuroraDesktop)
    set_target_properties(aurora_macos_dmg PROPERTIES FOLDER "packaging")
    return()
endif()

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

set(_aurora_iss "${CMAKE_CURRENT_SOURCE_DIR}/windows/AURORA.iss")

# aurora-mcp.exe (M6c) goes into the installer next to AURORA.exe.
set(_aurora_mcp_define)
if(TARGET aurora_mcp)
    set(_aurora_mcp_define "/DMcpExe=$<SHELL_PATH:$<TARGET_FILE:aurora_mcp>>")
endif()

add_custom_target(aurora_installer
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_aurora_installer_dir}"
    COMMAND "${CMAKE_COMMAND}"
        "-DREPO_ROOT=${PROJECT_SOURCE_DIR}"
        "-DAPP_VERSION=${PROJECT_VERSION}"
        "-DOUTPUT=${_aurora_source_info}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/WriteSourceInfo.cmake"
    COMMAND "${AURORA_ISCC}" /Q
        "/DAppVersion=${PROJECT_VERSION}"
        "/DAppExe=$<SHELL_PATH:$<TARGET_FILE:AuroraDesktop>>"
        "/DRepoRoot=$<SHELL_PATH:${PROJECT_SOURCE_DIR}>"
        "/DSourceInfo=$<SHELL_PATH:${_aurora_source_info}>"
        "/DOutputDir=$<SHELL_PATH:${_aurora_installer_dir}>"
        ${_aurora_mcp_define}
        "$<SHELL_PATH:${_aurora_iss}>"
    SOURCES "${_aurora_iss}" WriteSourceInfo.cmake windows/test-installer.ps1
    COMMENT "Building the AURORA Windows installer"
    VERBATIM)

add_dependencies(aurora_installer AuroraDesktop)
if(TARGET aurora_mcp)
    add_dependencies(aurora_installer aurora_mcp)
endif()
set_target_properties(aurora_installer PROPERTIES FOLDER "packaging")
