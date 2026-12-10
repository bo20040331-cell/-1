# Writes SOURCE.txt for the installer: which source code this build came from
# (AGPL-3.0 section 6 asks binaries to point to their exact source).
# SPDX-License-Identifier: AGPL-3.0-only
#
# Usage: cmake -DREPO_ROOT=<dir> -DAPP_VERSION=<x.y.z> -DOUTPUT=<file> -P WriteSourceInfo.cmake

foreach(var REPO_ROOT APP_VERSION OUTPUT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "WriteSourceInfo.cmake: ${var} is not set")
    endif()
endforeach()

set(commit "unknown")
set(local_changes "")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
        WORKING_DIRECTORY "${REPO_ROOT}"
        OUTPUT_VARIABLE git_commit OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE git_result ERROR_QUIET)
    if(git_result EQUAL 0 AND git_commit)
        set(commit "${git_commit}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no
            WORKING_DIRECTORY "${REPO_ROOT}"
            OUTPUT_VARIABLE git_status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(git_status)
            set(local_changes "\r\nNote: this build also contains changes that were not committed.")
        endif()
    endif()
endif()

set(repo_url "https://github.com/bo20040331-cell/-1")
if(commit STREQUAL "unknown")
    set(source_line "Source code: ${repo_url}")
else()
    set(source_line "Source code of this build: ${repo_url}/tree/${commit}")
endif()

file(WRITE "${OUTPUT}"
"AURORA ${APP_VERSION}\r
\r
AURORA is free software under the GNU Affero General Public License v3.0\r
(see LICENSE.txt). You may get, change and share its source code.\r
\r
${source_line}\r
Commit: ${commit}${local_changes}\r
\r
Third-party components and their licenses: THIRD_PARTY_LICENSES.md\r
")
