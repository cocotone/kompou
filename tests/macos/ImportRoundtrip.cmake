# `kompou import` of a .pkg or .dmg that Kompou built (src/pkg/Import.h), for PkgTests.cmake: build a definition with a
# fixed time, import the package, build the imported definition again with the time that the import reports, and compare.
# The rebuilt package, its uninstaller and the disk image must have the same bytes as the originals; a .pkg is also
# compared with `kompou diff`, which must find no differences. The uninstaller itself is refused (KOMPOU8008).
#   cmake -DKOMPOU=<kompou> -DENTRY=<installer.ts> -DKIND=pkg|dmg -DWORK=<folder> [-DEXPECT=<code>] [-DRELEASE=<release>]
#         [-DCULTURE=<culture>] -P ImportRoundtrip.cmake
# EXPECT: a warning that the import must report (KOMPOU8007 for a .pkg built with `uninstaller: false`).
# RELEASE: KOMPOU_TEST_RELEASE for the original build (the second release of tests/macos/previous.ts, ...); the imported
# definition is built without it.
# CULTURE: --culture for the original build, a package in this language alone.
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(ENV{SOURCE_DATE_EPOCH} 1700000000)
if(RELEASE)
  set(ENV{KOMPOU_TEST_RELEASE} ${RELEASE})
endif()
set(_culture)
if(CULTURE)
  set(_culture --culture ${CULTURE})
endif()
execute_process(COMMAND "${KOMPOU}" build "${ENTRY}" --target ${KIND} ${_culture} -o "${WORK}/original.${KIND}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the definition does not build (${rc}):\n${out}${err}")
endif()
unset(ENV{SOURCE_DATE_EPOCH})
unset(ENV{KOMPOU_TEST_RELEASE})

execute_process(COMMAND "${KOMPOU}" import "${WORK}/original.${KIND}" -o "${WORK}/imported/installer.ts"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kompou import failed (${rc})")
endif()
if(EXPECT AND NOT "${out}${err}" MATCHES "warning ${EXPECT}")
  message(FATAL_ERROR "the import does not warn ${EXPECT}")
elseif(NOT EXPECT AND "${out}${err}" MATCHES "warning KOMPOU")
  message(FATAL_ERROR "the import warns")
endif()
if(NOT out MATCHES "SOURCE_DATE_EPOCH=([0-9]+)")
  message(FATAL_ERROR "the import does not tell the time of the package")
endif()
set(_time "${CMAKE_MATCH_1}")
if(NOT _time STREQUAL "1700000000")
  message(FATAL_ERROR "the import reports the time ${_time}, not 1700000000")
endif()

set(ENV{SOURCE_DATE_EPOCH} ${_time})
execute_process(COMMAND "${KOMPOU}" build "${WORK}/imported/installer.ts" --target ${KIND} -o "${WORK}/imported/original.${KIND}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the imported definition does not build (${rc}):\n${out}${err}")
endif()

function(_same_bytes a b)
  file(SHA256 "${a}" _ha)
  file(SHA256 "${b}" _hb)
  if(NOT _ha STREQUAL _hb)
    message(FATAL_ERROR "${b} differs from ${a}")
  endif()
endfunction()

if(KIND STREQUAL "pkg")
  execute_process(COMMAND "${KOMPOU}" diff "${WORK}/original.pkg" "${WORK}/imported/original.pkg"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT out MATCHES "^no differences")
    message(FATAL_ERROR "the rebuilt package differs from the original:\n${out}${err}")
  endif()
  _same_bytes("${WORK}/original.pkg" "${WORK}/imported/original.pkg")
  if(EXISTS "${WORK}/Uninstall original.pkg")
    _same_bytes("${WORK}/Uninstall original.pkg" "${WORK}/imported/Uninstall original.pkg")
    execute_process(COMMAND "${KOMPOU}" import "${WORK}/Uninstall original.pkg" -o "${WORK}/uninstaller/installer.ts"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(rc EQUAL 0 OR NOT "${out}${err}" MATCHES "error KOMPOU8008")
      message(FATAL_ERROR "the uninstaller is not refused with KOMPOU8008 (${rc}):\n${out}${err}")
    endif()
  endif()
else()
  _same_bytes("${WORK}/original.dmg" "${WORK}/imported/original.dmg")
endif()
message("the rebuilt ${KIND} has the same bytes as the original")
