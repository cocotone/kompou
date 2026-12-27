# The tests of building Linux packages (--target deb and rpm, docs/linux.md) from the command line, for tests/CMakeLists.txt and
# porting/common/tests/CMakeLists.txt (include()), so that they run on Windows, macOS and Linux. They need an esbuild.
#   _linux_out      the folder for what they write
#   _linux_env      optional: environment variables of kompou (KOMPOU_ESBUILD, where it does not find esbuild itself)
#   KOMPOU_BSDTAR   optional: the program that reads the packages back
# Installing the packages, by hand in a throwaway system: tests/linux/install-check.sh (Debian, Ubuntu) and
# install-check-rpm.sh (Fedora, RHEL).
get_filename_component(_linux_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(_linux_keys "${_linux_root}/tests/integration/keys-linux.ts")

# The same package from two builds, read back by bsdtar.
set(_linux_tests "")
foreach(_name Deb Rpm)
  string(TOLOWER ${_name} _format)
  add_test(NAME linux.keys-${_format}
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_linux_keys}" "-DWORK=${_linux_out}/keys-${_format}"
                   "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_LIST_DIR}/${_name}Archive.cmake")
  list(APPEND _linux_tests linux.keys-${_format})
endforeach()
add_test(NAME linux.source-date-epoch
         COMMAND ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=yesterday
                 $<TARGET_FILE:kompou> build "${_linux_keys}" --target deb -o "${_linux_out}/sde.deb")
set_tests_properties(linux.source-date-epoch PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU4104")
# What these packages do not have: the options of Windows Installer packages, and signing.
foreach(_format deb rpm)
  foreach(_option --validate --dry-run)
    add_test(NAME linux.refused-${_format}${_option}
             COMMAND kompou build "${_linux_keys}" --target ${_format} ${_option} -o "${_linux_out}/refused.${_format}")
    set_tests_properties(linux.refused-${_format}${_option} PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0004 at ${_option}")
    list(APPEND _linux_tests linux.refused-${_format}${_option})
  endforeach()
endforeach()
add_test(NAME linux.refused-stage COMMAND kompou stage "${_linux_keys}" --target deb -o "${_linux_out}/refused-staging")
set_tests_properties(linux.refused-stage PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0003")
# Definitions that a Linux target rejects, as tests/fail (`// expect: CODE ...`): each code, and no package. Those named
# rpm-* are built with --target rpm, the others with --target deb.
file(GLOB _linux_failing "${CMAKE_CURRENT_LIST_DIR}/fail/*.ts")
foreach(_entry IN LISTS _linux_failing)
  get_filename_component(_stem "${_entry}" NAME_WE)
  file(STRINGS "${_entry}" _first LIMIT_COUNT 1)
  string(REGEX MATCHALL "KOMPOU[0-9]+" _codes "${_first}")
  set(_format deb)
  if(_stem MATCHES "^rpm-")
    set(_format rpm)
  endif()
  set(_linux_build kompou build "${_entry}" --target ${_format} -o "${_linux_out}/linux-fail-${_stem}.${_format}")
  add_test(NAME linux.fail.${_stem} COMMAND ${_linux_build})
  set_tests_properties(linux.fail.${_stem} PROPERTIES WILL_FAIL TRUE)
  list(APPEND _linux_tests linux.fail.${_stem})
  foreach(_one IN LISTS _codes)
    add_test(NAME linux.fail.${_stem}.${_one} COMMAND ${_linux_build})
    set_tests_properties(linux.fail.${_stem}.${_one} PROPERTIES PASS_REGULAR_EXPRESSION "error ${_one}")
    list(APPEND _linux_tests linux.fail.${_stem}.${_one})
  endforeach()
endforeach()
if(_linux_env)
  set_tests_properties(${_linux_tests} linux.refused-stage PROPERTIES ENVIRONMENT "${_linux_env}")
  set_tests_properties(linux.source-date-epoch PROPERTIES ENVIRONMENT "${_linux_env}")
endif()
