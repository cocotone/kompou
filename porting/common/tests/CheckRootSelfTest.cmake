# Self test of CheckRoot.cmake: a made-up root with one replaced file. The check must pass with the recorded hash,
# fail in strict mode when the root file changes (and only warn otherwise), fail when a root file is not classified,
# and check the replacements per OS (<os>:<file>).
#
#   cmake -DPORTING=<porting dir> -DWORK=<scratch dir> -P CheckRootSelfTest.cmake
cmake_minimum_required(VERSION 3.25)  # policies for a script (IN_LIST needs CMP0057 on CMake 3.x)

set(root "${WORK}/root")
set(porting "${root}/porting")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${root}/src/core" "${porting}/common/src/core")
file(WRITE "${root}/src/core/A.cpp" "int a() { return 1; }\r\n")  # CRLF: hashed as LF
file(WRITE "${porting}/common/src/core/A.cpp" "int a() { return 2; }\n")

include("${PORTING}/common/cmake/CheckRoot.cmake")
string(SHA256 hash "int a() { return 1; }\n")

function(write_sources text)
    file(WRITE "${WORK}/RootSources.cmake"
        "macro(kompou_root_source path target disposition)\n"
        "  list(APPEND KOMPOU_ROOT_SOURCES \"\${path}\")\n"
        "  set(\"KOMPOU_ROOT_SOURCE_TARGET_\${path}\" \"\${target}\")\n"
        "  set(\"KOMPOU_ROOT_SOURCE_DISPOSITION_\${path}\" \"\${disposition}\")\n"
        "  set(\"KOMPOU_ROOT_SOURCE_ARGS_\${path}\" \"\${ARGN}\")\n"
        "endmacro()\n${text}\n")
endfunction()

function(expect name strict should_pass)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -DROOT=${root} -DPORTING=${porting} -DROOT_SOURCES=${WORK}/RootSources.cmake
                -DSTRICT=${strict} -P "${PORTING}/common/cmake/CheckRoot.cmake"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(should_pass AND NOT rc EQUAL 0)
        message(FATAL_ERROR "${name}: CheckRoot failed but should pass:\n${out}${err}")
    elseif(NOT should_pass AND rc EQUAL 0)
        message(FATAL_ERROR "${name}: CheckRoot passed but should fail:\n${out}${err}")
    endif()
    set(last_output "${out}${err}" PARENT_SCOPE)
endfunction()

write_sources("kompou_root_source(core/A.cpp LIB REPLACED common/src/core/A.cpp ${hash})")
expect("recorded hash" ON TRUE)

# Replacements per OS (<os>:<file>): each must exist; only macos and linux are OSes.
write_sources("kompou_root_source(core/A.cpp LIB REPLACED macos:common/src/core/A.cpp linux:common/src/core/A.cpp ${hash})")
expect("a replacement per OS" ON TRUE)
write_sources("kompou_root_source(core/A.cpp LIB REPLACED macos:common/src/core/A.cpp linux:common/src/core/A-linux.cpp ${hash})")
expect("a replacement per OS, one missing" OFF FALSE)
write_sources("kompou_root_source(core/A.cpp LIB REPLACED windows:common/src/core/A.cpp ${hash})")
expect("a replacement for an unknown OS" OFF FALSE)
write_sources("kompou_root_source(core/A.cpp LIB REPLACED common/src/core/A.cpp)")
expect("a replacement without its hash" OFF FALSE)

write_sources("kompou_root_source(core/A.cpp LIB REPLACED common/src/core/A.cpp ${hash})")

file(WRITE "${root}/src/core/A.cpp" "int a() { return 3; }\n")
expect("changed root file, strict" ON FALSE)
expect("changed root file, not strict" OFF TRUE)
if(NOT last_output MATCHES "changed since")
    message(FATAL_ERROR "changed root file, not strict: no warning:\n${last_output}")
endif()

file(WRITE "${root}/src/core/B.cpp" "int b();\n")
expect("unclassified file" OFF FALSE)

write_sources("kompou_root_source(core/A.cpp LIB REPLACED common/src/core/A.cpp ${hash})\nkompou_root_source(core/B.cpp LIB AS_IS)\nkompou_root_source(core/C.cpp LIB AS_IS)")
expect("classified file missing in the root" OFF FALSE)

file(REMOVE_RECURSE "${WORK}")
message(STATUS "CheckRoot self test passed")
