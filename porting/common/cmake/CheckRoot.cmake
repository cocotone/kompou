# Checks that porting/ still matches the root:
#
#   1. every .cpp under the root src/ is classified in RootSources.cmake (and every classified file exists);
#   2. the root file behind each replacement has not changed since the replacement was written.
#
# Porting.cmake runs it at configure time: (1) always stops the configure step; (2) is a warning locally and an
# error with -DKOMPOU_PORTING_STRICT=ON (CI).
#
# As a script:
#   cmake [-DSTRICT=ON] [-DPRINT_HASHES=ON] -P porting/common/cmake/CheckRoot.cmake
#     STRICT        a changed replacement source is an error (CI)
#     PRINT_HASHES  print the current hash of every replaced root file (to update RootSources.cmake)
#     ROOT, PORTING, ROOT_SOURCES   other locations (the self test uses them)

# As a script (cmake -P) there is no project to set the policies: without this, CMake 3.x reads IN_LIST with its old
# meaning (CMP0057). Functions keep the policies of the place they are defined, so this comes first.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    cmake_minimum_required(VERSION 3.25)
endif()

# Hash of a root file as RootSources.cmake records it: SHA-256 of the content with CRLF read as LF, so that a
# checkout with core.autocrlf (Windows) gives the same value.
function(kompou_root_file_hash file out)
    file(READ "${file}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 hash "${content}")
    set(${out} "${hash}" PARENT_SCOPE)
endfunction()

# kompou_check_root(<root> <porting dir> <strict> <print hashes> <result var>)
# Sets <result var> to TRUE when nothing is wrong. Messages go to message(); errors are SEND_ERROR so that every
# problem is listed before the configure step (or the script) fails.
function(kompou_check_root root porting strict print_hashes result)
    set(ok TRUE)
    set(valid_targets QUICKJS LIB CLI GUI HEADER)
    set(valid_dispositions AS_IS REPLACED MACOS MACOS_IMPORT LINUX ANY_IMPORT MACOS_OR_LINUX PENDING EXCLUDED)

    file(GLOB_RECURSE found RELATIVE "${root}/src" "${root}/src/*.cpp")
    list(SORT found)
    foreach(path IN LISTS found)
        if(NOT path IN_LIST KOMPOU_ROOT_SOURCES)
            message(SEND_ERROR
                "porting: the root has a new source file src/${path} that porting/common/cmake/RootSources.cmake "
                "does not classify. Add a kompou_root_source() line for it (AS_IS, REPLACED, MACOS, MACOS_IMPORT, LINUX, ANY_IMPORT, MACOS_OR_LINUX, PENDING or EXCLUDED).")
            set(ok FALSE)
        endif()
    endforeach()

    foreach(path IN LISTS KOMPOU_ROOT_SOURCES)
        set(target "${KOMPOU_ROOT_SOURCE_TARGET_${path}}")
        set(disposition "${KOMPOU_ROOT_SOURCE_DISPOSITION_${path}}")
        set(args "${KOMPOU_ROOT_SOURCE_ARGS_${path}}")
        if(NOT target IN_LIST valid_targets OR NOT disposition IN_LIST valid_dispositions)
            message(SEND_ERROR "porting: RootSources.cmake: src/${path}: unknown target '${target}' or disposition '${disposition}'.")
            set(ok FALSE)
            continue()
        endif()
        if(NOT EXISTS "${root}/src/${path}")
            message(SEND_ERROR
                "porting: RootSources.cmake classifies src/${path}, which is no longer in the root. "
                "Remove its line (and its replacement, if any).")
            set(ok FALSE)
            continue()
        endif()
        if(NOT disposition STREQUAL "REPLACED")
            continue()
        endif()
        list(LENGTH args n)
        if(n LESS 2)
            message(SEND_ERROR "porting: RootSources.cmake: src/${path}: REPLACED needs <replacement>... <sha256>.")
            set(ok FALSE)
            continue()
        endif()
        list(POP_BACK args recorded)
        set(replacement "")  # for the messages: the replacements as written
        foreach(r IN LISTS args)
            if(NOT r MATCHES "^((macos|linux):)?([^:]+)$")
                message(SEND_ERROR "porting: RootSources.cmake: src/${path}: '${r}' is not <file> or <os>:<file> (macos, linux).")
                set(ok FALSE)
            elseif(NOT EXISTS "${porting}/${CMAKE_MATCH_3}")
                message(SEND_ERROR "porting: the replacement porting/${CMAKE_MATCH_3} of src/${path} does not exist.")
                set(ok FALSE)
            endif()
        endforeach()
        list(JOIN args ", " replacement)
        kompou_root_file_hash("${root}/src/${path}" current)
        if(print_hashes)
            message(STATUS "src/${path} ${current}")
        endif()
        if(NOT current STREQUAL recorded)
            string(CONCAT text
                "porting: the root file src/${path} changed since its replacement (${replacement}, under porting/) "
                "was written. Review the replacement against the root change, then record the new hash in "
                "RootSources.cmake: ${current}")
            if(strict)
                message(SEND_ERROR "${text}")
                set(ok FALSE)
            else()
                message(WARNING "${text}")
            endif()
        endif()
    endforeach()
    set(${result} ${ok} PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    get_filename_component(_default_porting "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
    if(NOT DEFINED PORTING)
        set(PORTING "${_default_porting}")
    endif()
    if(NOT DEFINED ROOT)
        get_filename_component(ROOT "${PORTING}/.." ABSOLUTE)
    endif()
    if(NOT DEFINED ROOT_SOURCES)
        set(ROOT_SOURCES "${CMAKE_CURRENT_LIST_DIR}/RootSources.cmake")
    endif()
    include("${ROOT_SOURCES}")
    kompou_check_root("${ROOT}" "${PORTING}" "${STRICT}" "${PRINT_HASHES}" _ok)
    if(NOT _ok)
        message(FATAL_ERROR "porting: CheckRoot found problems (above).")
    endif()
    list(LENGTH KOMPOU_ROOT_SOURCES _count)
    message(STATUS "porting: CheckRoot: ${_count} root source files classified, no problems.")
endif()
